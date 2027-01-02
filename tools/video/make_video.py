#!/usr/bin/env python3
"""A video of a game from a list of clips: headless runs, title cards,
captions, music. Our code (MIT). Run from a game's folder (core603.conf).

  make_video.py LIST.toml list                  what is in it: times, runs, disk
  make_video.py LIST.toml look TAKE [FROM UNTIL [EVERY]]
                                                a contact sheet of a take, small
  make_video.py LIST.toml make [CLIP...] [--size WxH] [--jobs N] [--again]
                                                the clips not made yet
  make_video.py LIST.toml join [CLIP...] [--size WxH]   the video, from the made clips

The runs repeat exactly, so a range chosen with `look` or a small `make`
is the same at full size. Pictures go straight from the headless program into
ffmpeg (--pipe): no PNGs. Everything lands in the list's `out` folder, a
folder a size: pictures of a game, never committed. The list's format:
docs/TECHNICAL.md 5, "A video from a clip list". Needs ffmpeg, Pillow, numpy.
"""
import argparse, concurrent.futures, hashlib, json, os, shlex, shutil, subprocess, sys, time, tomllib, wave
from fractions import Fraction

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))   # tools/
import game_conf

RATE = Fraction(125000, 2173)   # Model3::FRAME_HZ: 16 MHz / (656 * 424)
SOUND = 44100
HANDLE = 288                    # frames of sound kept before and after a take's clip (5 s), for the cards beside it
MB_4K = 0.54                    # a race picture at 4K, crf 12 (measured)

VIDEO_KEYS = {"size", "crf", "preset", "out", "font", "font_cell", "colour", "text_colour", "title_colour", "sound_fade", "loudness"}
LOOK_KEYS = {"env", "args"}
TAKE_KEYS = {"like", "set", "look", "press", "args", "env", "size", "scale", "game", "program", "eeprom", "volume", "note"}
MUSIC_KEYS = {"set", "track", "seconds", "file", "start", "volume"}
CLIP_KEYS = {"name", "take", "from", "until", "against", "card", "picture", "seconds", "file", "start",
             "text", "text_at", "text_seconds", "crop", "fade", "volume", "music", "note"}


def die(msg):
    sys.exit("make_video: " + msg)


def pair(size):
    w, _, h = size.partition("x")
    if not (w.isdigit() and h.isdigit()) or int(w) % 2 or int(h) % 2:
        die(f"size {size!r}: WxH, both even")
    return int(w), int(h)


def run(cmd, log=None, env=None, limit=None, cwd=None):
    if log:
        with open(log, "wb") as f:
            try:
                rc = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT, env=env, timeout=limit, cwd=cwd).returncode
            except subprocess.TimeoutExpired:
                rc = f"no end after {limit} s"
    else:
        rc = subprocess.run(cmd, stdin=subprocess.DEVNULL, env=env).returncode
    if rc:
        tail = open(log, errors="replace").read()[-1500:] if log else ""
        raise RuntimeError(f"{os.path.basename(cmd[0])} ended with {rc}" + (f" ({log}):\n{tail}" if log else ""))


FFMPEG = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y"]


class List:
    def __init__(self, path, size=None):
        self.conf = game_conf.load()
        path = os.path.abspath(path)
        with open(path, "rb") as f:
            d = tomllib.load(f)
        os.chdir(self.conf["ROOT"])   # the list's own paths are from the game's folder
        self.video = d.get("video", {})
        self.looks, self.music = d.get("look", {}), d.get("music", {})
        self.clips = d.get("clip", [])
        self.check(d)
        self.takes = {n: self.whole_take(n, d.get("take", {})) for n in d.get("take", {})}
        self.size = size or self.video.get("size", "1920x1080")
        self.w, self.h = pair(self.size)
        self.out = self.video.get("out", "out/video")
        self.dir = os.path.join(self.out, self.size)
        self.check_clips()

    def check(self, d):
        def known(what, t, keys):
            if bad := set(t) - keys:
                die(f"{what}: unknown {', '.join(sorted(bad))}")
        known("the list", d, {"video", "look", "take", "music", "clip"})
        known("[video]", self.video, VIDEO_KEYS)
        for kind, keys in (("look", LOOK_KEYS), ("take", TAKE_KEYS), ("music", MUSIC_KEYS)):
            for n, t in d.get(kind, {}).items():
                known(f"[{kind}.{n}]", t, keys)
        for i, c in enumerate(self.clips):
            known(f"clip {c.get('name', i + 1)}", c, CLIP_KEYS)

    def whole_take(self, name, takes, seen=()):
        """The take with what it is `like` under it."""
        if name in seen or name not in takes:
            die(f"take {name}: like itself" if name in seen else f"no take {name}")
        t = takes[name]
        base = self.whole_take(t["like"], takes, seen + (name,)) if "like" in t else {}
        whole = {**base, **t}
        whole["env"] = {**base.get("env", {}), **t.get("env", {})}
        whole.pop("like", None)
        if whole.get("look") and whole["look"] not in self.looks:
            die(f"take {name}: no look {whole['look']}")
        return whole

    def check_clips(self):
        names = set()
        for i, c in enumerate(self.clips):
            n = c.setdefault("name", f"clip{i + 1:03d}")
            if n in names or not n.replace("_", "").replace("-", "").isalnum():
                die(f"clip name {n!r}: used twice, or not letters, digits, - and _")
            names.add(n)
            if sum(k in c for k in ("take", "card", "file")) != 1:
                die(f"clip {n}: one of take, card, file")
            for t in filter(None, (c.get("take"), c.get("against"))):
                if t not in self.takes:
                    die(f"clip {n}: no take {t}")
            if "take" in c:
                if not 0 < c.get("from", 0) <= c.get("until", 0):
                    die(f"clip {n}: from and until, in frames")
            elif not c.get("seconds", 0) > 0:
                die(f"clip {n}: seconds")
            if "against" in c and "take" not in c:
                die(f"clip {n}: against goes with a take")
            if c.get("music", "none") != "none" and c["music"] not in self.music:
                die(f"clip {n}: no music {c['music']}")

    # --- facts of a clip

    def frames(self, c):
        return c["until"] - c["from"] + 1 if "take" in c else max(1, round(Fraction(c["seconds"]) * RATE))

    def pick(self, names):
        if missing := set(names) - {c["name"] for c in self.clips}:
            die(f"no clip {', '.join(sorted(missing))}")
        return [c for c in self.clips if not names or c["name"] in names]

    def path(self, c, ext):
        return os.path.join(self.dir, c["name"] + ext)

    def key(self, c):
        """What the clip's pictures and sound come from: changed, it is made again.
        (Volume and music only count in the join. A new build of the program is not seen: --again.)"""
        parts = {k: v for k, v in c.items() if k not in ("name", "volume", "music", "note")}
        for k in ("take", "against"):
            if k in c:
                t = self.takes[c[k]]
                parts[k] = [{x: y for x, y in t.items() if x not in ("note", "volume")}, self.looks.get(t.get("look"), {})]
        if "take" in c:
            parts["handle"] = HANDLE
        parts["video"] = {k: v for k, v in self.video.items() if k not in ("out", "sound_fade", "loudness", "size")}
        for f in (c.get("file"), c.get("picture")):
            if f:
                parts["mtime " + f] = os.path.getmtime(f) if os.path.exists(f) else 0
        return hashlib.sha256(json.dumps([self.size, parts], sort_keys=True).encode()).hexdigest()

    def made(self, c):
        try:
            return (open(self.path(c, ".key")).read() == self.key(c)
                    and os.path.exists(self.path(c, ".mp4")) and os.path.exists(self.path(c, ".wav")))
        except OSError:
            return False

    def headless(self, take, save, size):
        """The command and environment of a take's run, from its set's EEPROM."""
        look = self.looks.get(take.get("look"), {})
        conf = self.conf_of(take)
        game = take.get("set") or game_conf.sets(conf)[0]
        shutil.rmtree(save, ignore_errors=True)
        os.makedirs(save)
        e = os.path.join(conf["ROOT"], take["eeprom"]) if "eeprom" in take else game_conf.eeprom(conf, game)
        if e:
            shutil.copyfile(e, os.path.join(save, "eeprom.bin"))
        env = dict(os.environ)
        env.update({k: str(v) for k, v in {**look.get("env", {}), **take["env"]}.items()})
        program = os.path.abspath(take.get("program") or os.path.join(conf["ROOT"], "build", conf["HEADLESS"]))
        cmd = [program, "--data", "data/" + game, "--save", os.path.abspath(save), "--gpu", size]
        if take.get("press"):
            cmd += ["--press", take["press"]]
        return cmd + shlex.split(look.get("args", "")) + shlex.split(take.get("args", "")), env

    def conf_of(self, take):
        """This game's core603.conf, or another's: a take's `game`, that project's folder."""
        return game_conf.load(start=take["game"]) if "game" in take else self.conf

    # --- encoding

    def x264(self, crf=None):
        v = self.video
        return ["-an", "-c:v", "libx264", "-preset", v.get("preset", "veryfast"), "-crf", str(crf or v.get("crf", 12)),
                "-pix_fmt", "yuv420p", "-g", "58", "-colorspace", "bt709", "-color_primaries", "bt709",
                "-color_trc", "bt709", "-color_range", "tv", "-video_track_timescale", "125000", "-f", "mp4"]

    def fit(self, scale="bicubic"):
        return (f"scale={self.w}:{self.h}:force_original_aspect_ratio=decrease:force_divisible_by=2:flags={scale}"
                f":out_color_matrix=bt709:out_range=tv,pad={self.w}:{self.h}:(ow-iw)/2:(oh-ih)/2,setsar=1")

    def finish(self, c, n):
        """The filters after the picture has its size: the fades (seconds in, out)."""
        secs, (fin, fout) = float(n / RATE), self.fades(c)
        f = []
        if fin:
            f.append(f"fade=t=in:st=0:d={fin}")
        if fout:
            f.append(f"fade=t=out:st={secs - fout:.4f}:d={fout}")
        return "".join("," + x for x in f)

    def fades(self, c):
        f = c.get("fade", 0.4 if "card" in c else 0)
        return (f, f) if not isinstance(f, list) else (f[0], f[1])

    def caption(self, c):
        """The clip's caption as a picture of the video's size, or None."""
        if not c.get("text"):
            return None
        lines = [c["text"]] if isinstance(c["text"], str) else c["text"]
        p = os.path.abspath(self.path(c, ".text.png"))
        self.text_picture(lines, small=True, at=c.get("text_at", "bottom")).save(p)
        return p

    def encode(self, inputs, c, n, out, scale="bicubic", crf=None, plain=False):
        """The ffmpeg command: the pictures of `inputs` as clip c, n pictures."""
        cap, crop = None if plain else self.caption(c), ""
        if "crop" in c and not plain:   # a part of the picture, filling the frame: left, top, size (0..1)
            x, y, k = c["crop"]
            crop = f"crop=iw*{k}:ih*{k}:iw*{x}:ih*{y},"
        cmd, last = FFMPEG + inputs, "" if plain else self.finish(c, n)
        if cap:
            secs = min(float(n / RATE), c.get("text_seconds", 5) + 0.6)
            cmd += ["-loop", "1", "-framerate", str(RATE), "-i", cap]
            graph = (f"[0:v]{crop}{self.fit(scale)}[a];[1:v]format=rgba,fade=t=in:st=0.3:d=0.3:alpha=1,"
                     f"fade=t=out:st={max(secs - 0.6, 0.6):.4f}:d=0.3:alpha=1[b];[a][b]overlay=shortest=1{last}[v]")
        else:
            graph = f"[0:v]{crop}{self.fit(scale)}{last}[v]"
        return cmd + ["-filter_complex", graph, "-map", "[v]", "-frames:v", str(n)] + self.x264(crf) + [out]

    # --- the game's font

    def text_picture(self, lines, small=False, picture=None, at="bottom"):
        from PIL import Image, ImageColor
        font = self.video.get("font") or f"data/{game_conf.sets(self.conf)[0]}/font.png"
        if not os.path.exists(font):
            die(f"no {font}: the program makes it at its first start (or --arcade-pieces)")
        sheet = Image.open(font).convert("RGBA")
        cw, ch = pair(self.video.get("font_cell", "8x16"))
        adv = os.path.splitext(font)[0] + ".adv"
        adv = open(adv, "rb").read() if os.path.exists(adv) else None

        def glyph(x):
            i = ord(x) - 0x20
            box = (i % 16 * cw, i // 16 * ch, i % 16 * cw + cw, i // 16 * ch + ch)
            if i < 0 or box[3] > sheet.height:
                return None
            g = sheet.crop(box)
            return g if x == " " or g.getbbox() else None

        def line(text, colour):
            glyphs = [(x, glyph(x) or glyph(x.upper())) for x in text]
            if bad := "".join(x for x, g in glyphs if g is None):
                die(f"the font has no {bad!r} (in {text!r})")
            steps = [adv[ord(x) - 0x20] if adv and ord(x) - 0x20 < len(adv) else cw for x, g in glyphs]
            im = Image.new("RGBA", (max(sum(steps), 1) + cw, ch))
            at = 0
            for (x, g), s in zip(glyphs, steps):
                im.alpha_composite(g, (at, 0))
                at += s
            im = im.crop((0, 0, max(at, 1), ch))
            tint = Image.new("RGBA", im.size, ImageColor.getrgb(colour) + (255,))
            r, g, b, a = im.split()
            t = [Image.composite(x, y, r.point(lambda v: 255 if v > 200 else 0)) for x, y in zip(tint.split()[:3], (r, g, b))]
            return Image.merge("RGBA", (*t, a))

        title, body = self.video.get("title_colour", "#ffe600"), self.video.get("text_colour", "#ffffff")
        rows = [line(t, title if i == 0 and (len(lines) > 1 or not small) else body) for i, t in enumerate(lines)]
        # whole multiples of the font's pixels, for a picture 1080 high and letters 16 high (others by their height); the first line larger
        def times(i, r):
            want = (3 if i else 4) if small else (5 if i else 9)
            k = max(1, round(want * self.h / 1080 * 16 / ch))
            while k > 1 and r.width * k > self.w * 0.92:
                k -= 1
            return k
        rows = [r.resize((r.width * k, r.height * k), Image.NEAREST) for i, r in enumerate(rows) for k in [times(i, r)]]
        gap = round(self.h * (0.006 if small else 0.03))
        if picture:
            pic = Image.open(picture).convert("RGBA")
            k = min(self.w * 0.6 / pic.width, self.h * 0.4 / pic.height)
            rows.insert(0, pic.resize((round(pic.width * k), round(pic.height * k)), Image.LANCZOS))
        high = sum(r.height for r in rows) + gap * (len(rows) - 1)
        im = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0) if small else ImageColor.getrgb(self.video.get("colour", "#10183a")) + (255,))
        # small: at the bottom, "above" what a game writes in the bottom corner, or at the top
        y = (self.h - high) // 2 if not small else round(self.h * 0.02) if at == "top" else round(self.h * (0.79 if at == "above" else 0.95)) - high
        for r in rows:
            im.alpha_composite(r, (round(self.w * 0.04) if small else (self.w - r.width) // 2, max(y, 0)))
            y += r.height + gap
        return im

    # --- making

    def done(self, c, n):
        got = count_pictures(self.path(c, ".part.mp4"))
        if got != n:
            raise RuntimeError(f"clip {c['name']}: {got} pictures, {n} wanted")
        os.replace(self.path(c, ".part.mp4"), self.path(c, ".mp4"))
        with open(self.path(c, ".key"), "w") as f:
            f.write(self.key(c))
        mb = os.path.getsize(self.path(c, ".mp4")) / 1e6
        print(f"{c['name']}: {n} pictures, {float(n / RATE):.1f} s, {mb:.1f} MB", flush=True)

    def make_card(self, c):
        n, p = self.frames(c), self.path(c, ".card.png")
        self.text_picture(c["card"], picture=c.get("picture")).save(p)
        silence(self.path(c, ".wav"), n)
        run(self.encode(["-loop", "1", "-framerate", str(RATE), "-i", p], c, n, self.path(c, ".part.mp4")), self.path(c, ".log"))
        self.done(c, n)

    def make_file(self, c):
        """A clip of a recorded file (a window's, a phone's), its sound with it, or a still."""
        n, src = self.frames(c), ["-ss", str(c.get("start", 0)), "-i", c["file"]]
        if c["file"].lower().endswith((".png", ".jpg")):   # a still
            src = ["-loop", "1", "-framerate", str(RATE), "-i", c["file"]]
        cmd = self.encode(src, c, n, self.path(c, ".part.mp4"))
        i = cmd.index("-filter_complex") + 1
        cmd[i] = cmd[i].replace("[0:v]", f"[0:v]fps={RATE},", 1)
        run(cmd, self.path(c, ".log"))
        streams = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a", "-show_entries", "stream=index", "-of", "csv=p=0", c["file"]],
                                 capture_output=True, text=True).stdout.split()
        if streams:
            run(FFMPEG + src + ["-t", f"{float(n / RATE):.4f}", "-vn", "-ac", "2", "-ar", str(SOUND), "-c:a", "pcm_s16le", self.path(c, ".wav")],
                self.path(c, ".log"))
        else:
            silence(self.path(c, ".wav"), n)
        self.done(c, n)

    def runs(self, clips):
        """The headless runs the clips need: [(take, [(from, until, clip, part)])], a
        take's ranges in one run where they do not overlap."""
        by = {}
        for c in clips:
            if "take" in c:
                for part in ("take", "against") if "against" in c else ("take",):
                    by.setdefault(c[part], []).append((c["from"], c["until"], c, part))
        out = []
        for take, ranges in by.items():
            lanes = []
            for r in sorted(ranges, key=lambda r: r[:2]):
                lane = next((l for l in lanes if l[-1][1] < r[0]), None)
                if lane is None:
                    lanes.append(lane := [])
                lane.append(r)
            out += [(take, l) for l in lanes]
        return out

    def part_path(self, c, part):
        return os.path.abspath(self.path(c, f".{part}.mp4" if "against" in c else ".part.mp4"))

    def make_run(self, number, take, ranges):
        t, d = self.takes[take], os.path.abspath(os.path.join(self.dir, f"run{number}"))
        size = t.get("size", self.size)
        pair(size)
        cmd, env = self.headless(t, os.path.join(d, "save"), size)
        for a, b, c, part in ranges:   # each range's encoder, a script of its own: {from}.sh
            enc = self.encode(["-f", "rawvideo", "-pix_fmt", "rgba", "-s", "SIZE", "-r", str(RATE), "-i", "-"], c, b - a + 1,
                              self.part_path(c, part), t.get("scale", "bicubic"), 8 if "against" in c else None, "against" in c)
            with open(os.path.join(d, f"{a}.sh"), "w") as f:
                f.write("exec " + shlex.join(enc).replace("-s SIZE", '-s "$1"') + "\n")   # (the CRT look's pictures have a size of their own)
        wav = os.path.join(d, "sound.wav")
        log = os.path.join(d, "log")
        t0 = time.time()
        run(cmd + ["--frames", str(max(r[1] for r in ranges) + HANDLE), "--out", d, "--wav", wav,
                   "--pipe", ",".join(f"{a}-{b}" for a, b, *_ in ranges), f"sh \"{d}/{{from}}.sh\" {{size}}"],
            log, env, cwd=self.conf_of(t)["ROOT"])
        for a, b, c, part in ranges:
            if part == "take":
                cut_sound(wav, max(1, a - HANDLE), b + HANDLE, self.path(c, ".wav"))
            if "against" not in c:
                self.done(c, b - a + 1)
        print(f"  ({take}: {sum(r[1] - r[0] + 1 for r in ranges)} pictures in {time.time() - t0:.0f} s)", flush=True)
        shutil.rmtree(d)

    def wipe(self, c):
        """`against`: the other take first, wiped to the clip's own from left to right."""
        n = self.frames(c)
        secs = float(n / RATE)
        inputs = ["-i", self.part_path(c, "against"), "-i", self.part_path(c, "take")]
        cmd = self.encode(inputs, c, n, self.path(c, ".part.mp4"))
        i = cmd.index("-filter_complex") + 1
        # over the middle half; both play on, picture for picture; blend picks a side for each pixel
        x = f"W*clip((T-{secs / 4:.4f})/{secs / 2:.4f},0,1)"
        base = f"[0:v][1:v]blend=all_expr='if(lt(X,{x}),B,A)'[w];"
        cmd[i] = base + cmd[i].replace("[0:v]", "[w]", 1).replace("[1:v]", "[2:v]", 1)
        run(cmd, self.path(c, ".log"))
        for part in ("take", "against"):
            os.remove(self.part_path(c, part))
        self.done(c, n)

    def make(self, clips, jobs):
        os.makedirs(self.dir, exist_ok=True)
        runs = self.runs(clips)
        with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
            work = [pool.submit(self.make_run, i, *r) for i, r in enumerate(runs)]
            work += [pool.submit(self.make_card if "card" in c else self.make_file, c) for c in clips if "take" not in c]
            bad = [e for e in (w.exception() for w in work) if e]
        for e in bad:
            print(f"make_video: {e}", file=sys.stderr)
        if bad:
            sys.exit(1)
        for c in clips:
            if "against" in c:
                self.wipe(c)

    # --- the join

    def music_sound(self, name):
        """The music as samples (N x 2, float)."""
        m = self.music[name]
        game = m.get("set") or game_conf.sets(self.conf)[0]
        os.makedirs(self.out, exist_ok=True)   # (kept: the music board alone runs at about its own speed)
        p = os.path.join(self.out, f"music-{name}.wav")
        key = json.dumps([game, m.get("track"), m.get("seconds", 180), m.get("file")])
        if os.path.exists(p) and os.path.exists(p + ".key") and open(p + ".key").read() == key:
            pass
        elif "track" in m:
            run([os.path.join("build", self.conf["HEADLESS"]), "--data", "data/" + game, "--dsb-track", str(m["track"]),
                 "--seconds", str(m.get("seconds", 180)), "--wav", p], p + ".log")
        else:
            run(FFMPEG + ["-i", m["file"], "-vn", "-ac", "2", "-ar", str(SOUND), "-c:a", "pcm_s16le", p], p + ".log")
        with open(p + ".key", "w") as f:
            f.write(key)
        s = read_sound(p)[round(m.get("start", 0) * SOUND):]
        return s * m.get("volume", 1.0)

    def join(self, clips):
        import numpy as np
        if left := [c["name"] for c in clips if not self.made(c)]:
            die(f"not made yet, or changed since: {', '.join(left)}")
        total = sum(self.frames(c) for c in clips)
        mix = np.zeros((sample_at(total), 2), np.float32)
        at, starts, fade = 0, [], self.video.get("sound_fade", 0.15)
        for i, c in enumerate(clips):
            a, b = sample_at(at), sample_at(at + self.frames(c))
            s = read_sound(self.path(c, ".wav")) * c.get("volume", self.takes[c["take"]].get("volume", 1.0) if "take" in c else 1.0)
            fin, fout = (max(f, fade) for f in self.fades(c))
            if "take" in c:
                # a card beside it hears it too: its sound comes in before its picture
                # (a J cut, under the card's last two thirds) and goes on after (an L cut,
                # under the first two thirds of the next card)
                kept = sample_at(c["from"] - 1) - sample_at(max(0, c["from"] - 1 - HANDLE))
                before = self.under_card(clips[i - 1], kept) if i else 0
                after = self.under_card(clips[i + 1], len(s) - kept - (b - a)) if i + 1 < len(clips) else 0
                s = s[kept - before:kept + (b - a) + after]
                fin, fout = before / SOUND or fin, after / SOUND or fout
                a -= before
            else:
                s = s[:b - a]
            s = faded(s, fin, fout)[:len(mix) - a]
            mix[a:a + len(s)] += s
            if "music" in c:
                starts.append((sample_at(at), c["music"]))
            at += self.frames(c)
        ends = [s[0] for s in starts[1:]] + [len(mix)]
        for (a, name), b in zip(starts, ends):
            if name != "none":
                s = self.music_sound(name)[:b - a]
                if len(s) < b - a:
                    print(f"music {name}: {len(s) / SOUND:.0f} s for {(b - a) / SOUND:.0f}: silent after (its seconds)")
                out_ = max(1.5, self.fades(clips[-1])[1]) if b == len(mix) else 1.5   # the last tune goes down with the last picture
                mix[a:a + len(s)] += faded(s, 0.05, out_)
        wav, names = os.path.join(self.dir, "video.wav"), os.path.join(self.dir, "clips.txt")
        write_sound(wav, mix * (0.5 * 32767 / max(float(np.abs(mix).max()), 1)))
        # the whole brought to one loudness (LUFS; -14 is what YouTube plays at), its peaks held under -1.5 dB
        want, is_ = self.video.get("loudness", -14), loudness(wav)
        limit = f"volume={want - is_:.2f}dB,aresample=176400,alimiter=limit=0.84:level=disabled,aresample={SOUND}"
        run(FFMPEG + ["-i", wav, "-af", limit, "-c:a", "pcm_s16le", wav + ".new.wav"], os.path.join(self.dir, "join.log"), limit=600)
        os.replace(wav + ".new.wav", wav)
        print(f"sound: {loudness(wav):.1f} LUFS")
        with open(names, "w") as f:
            f.writelines(f"file '{c['name']}.mp4'\n" for c in clips)
        out = os.path.join(self.out, f"video-{self.size}.mp4")
        run(FFMPEG + ["-f", "concat", "-i", names, "-i", wav, "-map", "0:v", "-map", "1:a", "-c:v", "copy", "-c:a", "aac", "-aac_coder", "fast", "-b:a", "384k",
                      "-ar", "48000", "-video_track_timescale", "125000", "-movflags", "+faststart", out], os.path.join(self.dir, "join.log"), limit=1800)
        got = count_pictures(out)
        if got != total:
            die(f"{out}: {got} pictures, {total} wanted")
        print(f"{out}: {got} pictures, {float(total / RATE):.1f} s, {os.path.getsize(out) / 1e6:.0f} MB")

    def under_card(self, c, most):
        """How long (samples) a clip beside the card c is heard under it; 0: not a card."""
        return min(round(sample_at(self.frames(c)) * 2 / 3), most) if "card" in c else 0

    # --- looking

    def show(self):
        at = 0
        for c in self.clips:
            n = self.frames(c)
            s = float(at / RATE)
            what = (f"{c['take']} {c['from']}-{c['until']}" + (f" against {c['against']}" if "against" in c else "") if "take" in c
                    else "card: " + " / ".join(c["card"]) if "card" in c else f"{c['file']} from {c.get('start', 0)} s")
            print(f"{int(s // 60)}:{s % 60:04.1f} {float(n / RATE):5.1f} s {'made' if self.made(c) else '    '} {c['name']}: {what}")
            at += n
        new = [c for c in self.clips if not self.made(c)]
        mb = MB_4K * self.w * self.h / (3840 * 2160)
        free = shutil.disk_usage(".").free / 1e9
        print(f"{float(at / RATE) / 60:.1f} min, {at} pictures at {self.size}; to make: {len(new)} clips in {len(self.runs(new))} runs, "
              f"{sum(self.frames(c) for c in new)} pictures, about {sum(self.frames(c) for c in new) * mb / 1000:.1f} GB at crf 12, "
              f"the joined video as much as all its clips; {free:.0f} GB free")

    def look(self, name, first, last, every):
        from PIL import Image, ImageDraw
        if name not in self.takes:
            die(f"no take {name}")
        d = os.path.abspath(os.path.join(self.out, "look", name))
        shutil.rmtree(d, ignore_errors=True)
        cmd, env = self.headless(self.takes[name], os.path.join(d, "save"), "320x180")
        shots = range(first, last + 1, every)
        run(cmd + ["--no-sound", "--frames", str(last), "--out", d, "--shot", ",".join(map(str, shots))], os.path.join(d, "log"), env, cwd=self.conf_of(self.takes[name])["ROOT"])
        across = 6
        sheet = Image.new("RGB", (across * 320, -(-len(shots) // across) * 180))
        draw = ImageDraw.Draw(sheet)
        for i, f in enumerate(shots):
            p = os.path.join(d, f"f{f:05d}.png")
            at = (i % across * 320, i // across * 180)
            with Image.open(p) as im:
                sheet.paste(im.convert("RGB"), at)
            os.remove(p)
            draw.rectangle((*at, at[0] + 40, at[1] + 12), fill="black")
            draw.text((at[0] + 3, at[1]), str(f), fill="yellow")
        sheet.save(d + ".jpg", quality=88)
        shutil.rmtree(d)
        print(f"{d}.jpg: frames {first}-{last}, every {every}")


# --- sound: a run's sound is its frames' one after another from frame 1

def sample_at(pictures):
    return round(pictures * SOUND / RATE)


def cut_sound(wav, first, last, out):
    """The sound of frames first to last (or the run's end)."""
    a = sample_at(first - 1)
    with wave.open(wav, "rb") as w, wave.open(out, "wb") as o:
        o.setparams((2, 2, SOUND, 0, "NONE", ""))
        w.setpos(min(a, w.getnframes()))
        o.writeframes(w.readframes(sample_at(last) - a))


def silence(out, pictures):
    with wave.open(out, "wb") as o:
        o.setparams((2, 2, SOUND, 0, "NONE", ""))
        o.writeframes(bytes(4 * sample_at(pictures)))


def read_sound(p):
    import numpy as np
    with wave.open(p, "rb") as w:
        return np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, 2).astype(np.float32)


def write_sound(p, s):
    import numpy as np
    with wave.open(p, "wb") as o:
        o.setparams((2, 2, SOUND, 0, "NONE", ""))
        o.writeframes(np.clip(s, -32768, 32767).astype("<i2").tobytes())


def faded(s, fin, fout):
    import numpy as np
    s = s.copy()
    for secs, end in ((fin, False), (fout, True)):
        n = min(round(secs * SOUND), len(s))
        if n:
            ramp = np.linspace(0, 1, n, dtype=np.float32)[:, None]
            if end:
                s[-n:] *= ramp[::-1]
            else:
                s[:n] *= ramp
    return s


def loudness(p):
    """A sound file's loudness (EBU R128, LUFS)."""
    r = subprocess.run(["ffmpeg", "-nostdin", "-hide_banner", "-i", p, "-af", "ebur128", "-f", "null", "-"], capture_output=True, text=True)
    return float(r.stderr.rsplit("I:", 1)[1].split()[0])


def count_pictures(p):
    r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v", "-count_packets", "-show_entries", "stream=nb_read_packets",
                        "-of", "csv=p=0", p], capture_output=True, text=True)
    return int(r.stdout.strip().strip(",") or 0) if r.returncode == 0 else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("list")
    ap.add_argument("what", choices=["list", "look", "make", "join"])
    ap.add_argument("names", nargs="*")
    ap.add_argument("--size")
    ap.add_argument("--jobs", type=int, default=1, help="runs at a time (small sizes)")
    ap.add_argument("--again", action="store_true", help="made clips too")
    a = ap.parse_args()
    v = List(a.list, a.size)
    if a.what == "list":
        v.show()
    elif a.what == "look":
        if len(a.names) not in (1, 3, 4) or not all(x.isdigit() for x in a.names[1:]):
            die("look TAKE [FROM UNTIL [EVERY]]")
        nums = [int(x) for x in a.names[1:]] or [2900, 9000]
        v.look(a.names[0], nums[0], nums[1], nums[2] if len(nums) > 2 else max(1, (nums[1] - nums[0]) // 60))
    elif a.what == "make":
        clips = [c for c in v.pick(a.names) if a.again or not v.made(c)]
        v.make(clips, a.jobs)
        print(f"{len(clips)} clips made")
    else:
        v.join(v.pick(a.names))


if __name__ == "__main__":
    main()
