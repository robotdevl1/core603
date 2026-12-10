#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 robotdevl1
"""A virtual game pad (Linux uinput) driven by a timeline, for running a
reference emulator's races with inputs (the maintainer allowed a uinput game pad,
never a keyboard). The pad exists only while this script runs.

  vpad.py --press "2:coin,3:start,6-60:gas,20-22:steer=-0.5" \
          --shots 30,45 --shot-dir out/sm -- CMD ARGS...

Times are seconds from the launch of CMD, or frames with --fps HZ (Model 3:
57.524). --steer-log FILE replays "frame wheel" lines (wheel 0x00-0xFF,
0x80 centre; our autopilot's M3_DRIVE_LOG) as the X axis, in frames: --fps
is needed; --press steer= ranges override it. Buttons: coin, start, view,
gear1..gear4, gas (Y axis up; gas=V part throttle), brake (Y axis down); steer=V sets the X axis
(-1 left .. 1 right; it stays until changed, 0 at the end of a range).
Button numbers as SDL sees them (1-based, Supermodel's JOYn_BUTTONm):
view 1, gear1-4 5-8, start 9, coin 10.

CMD runs inside gamescope's headless backend (no window; the GPU's GL) and
--shots are `gamescopectl screenshot` (current every time; >= 1 s apart:
requests closer together are dropped). Grabbing a rootful Xwayland instead
was stale with the GPU's GL (8 of 20 grabs differed) and slow with
llvmpipe; Supermodel's UI inputs (screenshot, save / load state) do not
fire from pad buttons. gamescope's PNGs carry alpha: `magick -alpha off`
before measuring.

Replaying our autopilot's lap in Supermodel (TECHNICAL 5d): our copy of its
ini has InputAccelerator = JOY1_YAXIS_NEG, InputBrake = JOY1_YAXIS_POS,
InputJoyXDeadZone / InputJoyYDeadZone = 0; run it with -true-hz -no-vsync
(else it runs 60 Hz); the clock starts at its "Extra Hardware:" line
(--sync); its race starts ~17 frames after ours for the same presses
(--steer-shift 17). It matches for ~15-20 s of a race, then a wall touch
parts the two (open loop).
"""
import argparse, fcntl, os, signal, struct, subprocess, sys, threading, time

EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
ABS_X, ABS_Y = 0, 1
BTN_FIRST = 0x120          # BTN_TRIGGER: SDL's button 0 (Supermodel's BUTTON1)
NBTN = 12
UI_SET_EVBIT, UI_SET_KEYBIT, UI_SET_ABSBIT = 0x40045564, 0x40045565, 0x40045567
UI_DEV_CREATE, UI_DEV_DESTROY = 0x5501, 0x5502
BUTTONS = {"view": 1, "gear1": 5, "gear2": 6, "gear3": 7, "gear4": 8,
           "start": 9, "coin": 10}
AXMAX = 32767


class Pad:
    def __init__(self):
        self.fd = os.open("/dev/uinput", os.O_WRONLY | os.O_NONBLOCK)
        fcntl.ioctl(self.fd, UI_SET_EVBIT, EV_KEY)
        fcntl.ioctl(self.fd, UI_SET_EVBIT, EV_ABS)
        for i in range(NBTN):
            fcntl.ioctl(self.fd, UI_SET_KEYBIT, BTN_FIRST + i)
        for a in (ABS_X, ABS_Y):
            fcntl.ioctl(self.fd, UI_SET_ABSBIT, a)
        absmax = [0] * 64; absmin = [0] * 64
        for a in (ABS_X, ABS_Y):
            absmax[a], absmin[a] = AXMAX, -AXMAX
        dev = struct.pack("80sHHHHI", b"vpad test pad", 3, 0x1234, 0x5678, 1, 0)
        dev += struct.pack("64i", *absmax) + struct.pack("64i", *absmin)
        dev += struct.pack("64i", *([0] * 64)) * 2
        os.write(self.fd, dev)
        fcntl.ioctl(self.fd, UI_DEV_CREATE)

    def ev(self, t, c, v):
        os.write(self.fd, struct.pack("llHHi", 0, 0, t, c, v))

    def set(self, buttons, x, y):
        for name, n in BUTTONS.items():
            self.ev(EV_KEY, BTN_FIRST + n - 1, 1 if name in buttons else 0)
        self.ev(EV_ABS, ABS_X, int(x * AXMAX))
        self.ev(EV_ABS, ABS_Y, int(y * AXMAX))
        self.ev(EV_SYN, 0, 0)

    def close(self):
        try:
            fcntl.ioctl(self.fd, UI_DEV_DESTROY)
        finally:
            os.close(self.fd)


def parse_press(s):
    """'T:what' or 'T1-T2:what' -> [(t1, t2, what)]; a point lasts 0.15 s."""
    out = []
    for item in filter(None, s.split(",")):
        when, what = item.split(":", 1)
        if "-" in when.lstrip("-"):
            a, b = when.split("-", 1)
            t1, t2 = float(a), float(b)
        else:
            t1 = float(when); t2 = None      # a point: 0.15 s
        out.append((t1, t2, what))
    return out


def state_at(events, t, steer=None, fps=0):
    buttons, x, y = set(), 0.0, 0.0
    if steer and fps:
        x = steer.get(int(t * fps), 0.0)
    for t1, t2, what in events:
        if not (t1 <= t < t2):
            continue
        if what.startswith("steer="):
            x = max(-1.0, min(1.0, float(what[6:])))
        elif what == "gas":
            y = -1.0
        elif what.startswith("gas="):     # part throttle 0..1 (needs an analog mapping: JOY1_YAXIS_NEG)
            y = -max(0.0, min(1.0, float(what[4:])))
        elif what == "brake":
            y = 1.0
        elif what in BUTTONS:
            buttons.add(what)
        else:
            sys.exit(f"vpad: unknown input {what!r}")
    return buttons, x, y


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--press", default="")
    ap.add_argument("--shots", default="", help="seconds, comma-separated")
    ap.add_argument("--shot-dir", default="out/vpad")
    ap.add_argument("--size", default="496x384", help="gamescope's output size")
    ap.add_argument("--fps", type=float, default=0, help="times are frames at this rate")
    ap.add_argument("--steer-log", default="", help="'frame wheel' lines (needs --fps)")
    ap.add_argument("--delay", type=float, default=0,
                    help="seconds from the start (launch or --sync) to CMD's frame 0")
    ap.add_argument("--steer-shift", type=int, default=0,
                    help="frames the steer log is played late (CMD's race starting later)")
    ap.add_argument("--sync", default="Extra Hardware:",
                    help="the clock starts when CMD prints a line with this ('' = at launch)")
    ap.add_argument("--end", type=float, default=0, help="SIGINT CMD at this second")
    ap.add_argument("--settle", type=float, default=1.0,
                    help="seconds between making the pad and launching CMD")
    ap.add_argument("cmd", nargs=argparse.REMAINDER)
    a = ap.parse_args()
    cmd = a.cmd[1:] if a.cmd[:1] == ["--"] else a.cmd
    if not cmd:
        sys.exit("vpad: no command")
    events = parse_press(a.press)
    shots = sorted(float(s) for s in a.shots.split(",") if s)
    steer = {}
    if a.steer_log:
        if not a.fps:
            sys.exit("vpad: --steer-log needs --fps")
        for line in open(a.steer_log):
            f, w = line.split()[:2]
            steer[int(f) + a.steer_shift] = max(-1.0, min(1.0, (int(w) - 0x80) / 0x7F))
    k = a.fps or 1.0   # frames -> seconds
    events = [(t1 / k, t1 / k + 0.15 if t2 is None else t2 / k, w) for t1, t2, w in events]
    if a.fps:
        shots = [t / a.fps for t in shots]
        a.end /= a.fps
    for e in events:
        state_at([e], e[0])          # validate names early
    os.makedirs(a.shot_dir, exist_ok=True)

    pad = Pad()
    proc = None
    try:
        time.sleep(a.settle)
        env = dict(os.environ, SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS="1")
        for k in ("WAYLAND_DISPLAY", "DISPLAY"):
            env.pop(k, None)
        w, h = a.size.split("x")
        gs = ["gamescope", "--backend", "headless", "-w", w, "-h", h, "-W", w, "-H", h,
              "--", "env", "SDL_VIDEODRIVER=x11", "stdbuf", "-oL"] + cmd
        log = open(os.path.join(a.shot_dir, "gamescope.log"), "w")
        proc = subprocess.Popen(gs, env=env, stderr=log, stdout=subprocess.PIPE, text=True)
        synced = threading.Event()
        if not a.sync:
            synced.set()
        def reader():
            for line in proc.stdout:
                if not synced.is_set() and a.sync in line:
                    clock[0] = time.monotonic(); synced.set()
                sys.stdout.write(line)
        clock = [time.monotonic()]
        threading.Thread(target=reader, daemon=True).start()
        if not synced.wait(60):
            sys.exit("vpad: no sync line")
        ctl = dict(os.environ, GAMESCOPE_WAYLAND_DISPLAY="gamescope-0")
        t0 = clock[0]
        last = None
        while proc.poll() is None:
            t = time.monotonic() - t0 - a.delay
            st = state_at(events, t, steer, a.fps)
            key = (tuple(sorted(st[0])), st[1], st[2])
            if key != last:
                pad.set(*st); last = key
            while shots and t >= shots[0]:
                name = f"f{round(shots[0] * a.fps):05d}" if a.fps else f"t{shots[0]:07.2f}"
                f = os.path.join(a.shot_dir, name + ".png")
                subprocess.run(["gamescopectl", "screenshot", os.path.abspath(f)],
                               env=ctl, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, check=False)
                print(f"vpad: {f}", flush=True)
                shots.pop(0)
            if a.end and t >= a.end:
                proc.send_signal(signal.SIGINT)
                proc.wait(timeout=20)
                break
            time.sleep(1 / 120)
    finally:
        if proc and proc.poll() is None:
            proc.send_signal(signal.SIGINT)
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                proc.kill()
        pad.close()


if __name__ == "__main__":
    main()
