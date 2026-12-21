#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 robotdevl1
"""A virtual racing wheel (Linux uinput) driven by a timeline, for testing
the program's wheel support without one (TECHNICAL 9b4).

  vwheel.py --press "1-2:steer=0.5,3-4:gas,5:up" -- build/<program> ARGS...

Laid out as common wheels show on Linux (as a joystick, not a gamepad):
  jaxis0  steering, 0..65535, the middle 32768
  jaxis1  clutch, jaxis2 accelerator, jaxis3 brake: 0..255, resting at 255
          (the top), 0 pressed fully
  jbutton0..15, jhat0 (the d-pad)
Inputs in --press: steer=V (-1 left .. 1 right; stays until changed, back
to the middle at the end of a range), gas / brake / clutch (=V for part,
0..1), buttons up (jbutton4, the right paddle), down (jbutton5), start
(jbutton9), view (jbutton10), coin (jbutton11), gear1..gear4 (jbutton12-15,
an H shifter), hat=up/down/left/right. Times are seconds from the launch of
CMD; a point lasts 0.15 s. --ids VID:PID (hex) sets the device's ids (by
default a test pair that names no maker). The wheel exists only while this
script runs; CMD's output passes through.

--ff FILE: the wheel declares force feedback (constant, spring, sine, gain,
autocentre; TECHNICAL 9c4) and writes what the program asks of it to FILE,
a line each: "T upload ID constant LEVEL dir D", "... spring COEFF",
"... sine MAG period MS", "T play ID" / "T stop ID", "T gain G",
"T autocenter A", "T erase ID" (T seconds from CMD's launch); each upload
ends "len MS" (the effect's length; 0 = what SDL sends for infinite).
--iforce (with --ff): answer like Linux's iforce driver: an upload to an
effect whose last one is less than 40 ms old is refused (EAGAIN, logged as
"refused") until the wheel would have answered; TECHNICAL 9c7.
"""
import argparse, fcntl, os, select, struct, subprocess, sys, time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import game_conf

# the device's name, as settings bind it: "<NAME> virtual wheel" (NAME from
# the game's core603.conf; Cab603's: "Cab603 virtual wheel")
WHEEL_NAME = (game_conf.load(required=False).get("NAME") or "core603") + " virtual wheel"

EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
ABS_X, ABS_Y, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y = 0, 1, 2, 5, 0x10, 0x11
BTN_FIRST, NBTN = 0x120, 16          # BTN_TRIGGER .. BTN_DEAD: SDL's jbutton0..15
UI_SET_EVBIT, UI_SET_KEYBIT, UI_SET_ABSBIT = 0x40045564, 0x40045565, 0x40045567
UI_DEV_CREATE, UI_DEV_DESTROY = 0x5501, 0x5502
# force feedback (linux/input.h, linux/uinput.h; 64-bit layouts)
EV_FF, EV_UINPUT, UI_FF_UPLOAD, UI_FF_ERASE = 0x15, 0x0101, 1, 2
FF_CONSTANT, FF_PERIODIC, FF_SPRING, FF_SINE, FF_GAIN, FF_AUTOCENTER = 0x52, 0x51, 0x53, 0x5a, 0x60, 0x61
UI_SET_FFBIT = 0x4004556b
FF_EFFECT = 48                       # struct ff_effect; its union from byte 16
UI_BEGIN_FF_UPLOAD = (3 << 30) | ((8 + 2 * FF_EFFECT) << 16) | (0x55 << 8) | 200
UI_END_FF_UPLOAD = (1 << 30) | ((8 + 2 * FF_EFFECT) << 16) | (0x55 << 8) | 201
UI_BEGIN_FF_ERASE = (3 << 30) | (12 << 16) | (0x55 << 8) | 202
UI_END_FF_ERASE = (1 << 30) | (12 << 16) | (0x55 << 8) | 203
BUTTONS = {"up": 4, "down": 5, "start": 9, "view": 10, "coin": 11,
           "gear1": 12, "gear2": 13, "gear3": 14, "gear4": 15}
HATS = {"up": (0, -1), "down": (0, 1), "left": (-1, 0), "right": (1, 0)}
AXES = {ABS_X: (0, 65535), ABS_Y: (0, 255), ABS_Z: (0, 255), ABS_RZ: (0, 255),
        ABS_HAT0X: (-1, 1), ABS_HAT0Y: (-1, 1)}


class Wheel:
    def __init__(self, vid, pid, ff=False):
        self.fd = os.open("/dev/uinput", (os.O_RDWR if ff else os.O_WRONLY) | os.O_NONBLOCK)
        self.ff = ff
        self.iforce = False
        self.last_up = {}
        if ff:
            fcntl.ioctl(self.fd, UI_SET_EVBIT, EV_FF)
            for b in (FF_CONSTANT, FF_PERIODIC, FF_SPRING, FF_SINE, FF_GAIN, FF_AUTOCENTER):
                fcntl.ioctl(self.fd, UI_SET_FFBIT, b)
        fcntl.ioctl(self.fd, UI_SET_EVBIT, EV_KEY)
        fcntl.ioctl(self.fd, UI_SET_EVBIT, EV_ABS)
        for i in range(NBTN):
            fcntl.ioctl(self.fd, UI_SET_KEYBIT, BTN_FIRST + i)
        absmax = [0] * 64; absmin = [0] * 64
        for a, (lo, hi) in AXES.items():
            fcntl.ioctl(self.fd, UI_SET_ABSBIT, a)
            absmin[a], absmax[a] = lo, hi
        dev = struct.pack("80sHHHHI", WHEEL_NAME.encode()[:79], 3, vid, pid, 1, 16 if ff else 0)
        dev += struct.pack("64i", *absmax) + struct.pack("64i", *absmin)
        dev += struct.pack("64i", *([0] * 64)) * 2
        os.write(self.fd, dev)
        fcntl.ioctl(self.fd, UI_DEV_CREATE)

    def ev(self, t, c, v):
        os.write(self.fd, struct.pack("llHHi", 0, 0, t, c, v))

    def set(self, st):
        self.ev(EV_ABS, ABS_X, round(32768 + st["steer"] * (32767 if st["steer"] > 0 else 32768)))
        for name, a in (("clutch", ABS_Y), ("gas", ABS_Z), ("brake", ABS_RZ)):
            self.ev(EV_ABS, a, round(255 * (1 - st[name])))
        hx, hy = HATS.get(st["hat"], (0, 0))
        self.ev(EV_ABS, ABS_HAT0X, hx)
        self.ev(EV_ABS, ABS_HAT0Y, hy)
        for name, n in BUTTONS.items():
            self.ev(EV_KEY, BTN_FIRST + n, 1 if name in st["buttons"] else 0)
        self.ev(EV_SYN, 0, 0)

    def ff_poll(self, out, t):
        """the program's force feedback requests, answered and logged"""
        while select.select([self.fd], [], [], 0)[0]:
            try:
                data = os.read(self.fd, 24)
            except BlockingIOError:
                return
            if len(data) < 24:
                return
            _, _, typ, code, val = struct.unpack("llHHi", data)
            if typ == EV_UINPUT and code == UI_FF_UPLOAD:
                buf = bytearray(struct.pack("Ii", val, 0) + bytes(2 * FF_EFFECT))
                fcntl.ioctl(self.fd, UI_BEGIN_FF_UPLOAD, buf)
                kind, eid, direction = struct.unpack_from("HhH", buf, 8)
                length = struct.unpack_from("H", buf, 8 + 10)[0]
                if self.iforce and t - self.last_up.get(eid, -1.0) < 0.04:
                    out.write("%.3f refused %d\n" % (t, eid))
                    struct.pack_into("i", buf, 4, -11)
                    fcntl.ioctl(self.fd, UI_END_FF_UPLOAD, buf)
                    continue
                self.last_up[eid] = t
                u = 8 + 16
                if kind == FF_CONSTANT:
                    what = "constant %d dir %04x" % (struct.unpack_from("h", buf, u)[0], direction)
                elif kind == FF_SPRING:
                    rs, ls, rc, lc = struct.unpack_from("HHhh", buf, u)
                    what = "spring %d %d sat %d %d" % (rc, lc, rs, ls)
                elif kind == FF_PERIODIC:
                    wave, period, mag = struct.unpack_from("HHh", buf, u)
                    what = "%s %d period %d dir %04x" % ("sine" if wave == FF_SINE else "wave%x" % wave, mag, period, direction)
                else:
                    what = "type %x" % kind
                out.write("%.3f upload %d %s len %d\n" % (t, eid, what, length))
                struct.pack_into("i", buf, 4, 0)
                fcntl.ioctl(self.fd, UI_END_FF_UPLOAD, buf)
            elif typ == EV_UINPUT and code == UI_FF_ERASE:
                buf = bytearray(struct.pack("IiI", val, 0, 0))
                fcntl.ioctl(self.fd, UI_BEGIN_FF_ERASE, buf)
                out.write("%.3f erase %d\n" % (t, struct.unpack_from("I", buf, 8)[0]))
                fcntl.ioctl(self.fd, UI_END_FF_ERASE, buf)
            elif typ == EV_FF and code == FF_GAIN:
                out.write("%.3f gain %d\n" % (t, val))
            elif typ == EV_FF and code == FF_AUTOCENTER:
                out.write("%.3f autocenter %d\n" % (t, val))
            elif typ == EV_FF:
                out.write("%.3f %s %d\n" % (t, "play" if val else "stop", code))

    def close(self):
        try:
            fcntl.ioctl(self.fd, UI_DEV_DESTROY)
        finally:
            os.close(self.fd)


def parse_press(s):
    out = []
    for item in filter(None, s.split(",")):
        when, what = item.split(":", 1)
        if "-" in when:
            a, b = when.split("-", 1)
            out.append((float(a), float(b), what))
        else:
            out.append((float(when), float(when) + 0.15, what))
    return out


def state_at(events, t):
    st = {"steer": 0.0, "gas": 0.0, "brake": 0.0, "clutch": 0.0, "hat": "", "buttons": set()}
    for t1, t2, what in events:
        if not (t1 <= t < t2):
            continue
        name, _, val = what.partition("=")
        if name == "steer":
            st["steer"] = max(-1.0, min(1.0, float(val)))
        elif name in ("gas", "brake", "clutch"):
            st[name] = max(0.0, min(1.0, float(val))) if val else 1.0
        elif name == "hat" and val in HATS:
            st["hat"] = val
        elif name in BUTTONS:
            st["buttons"].add(name)
        else:
            sys.exit(f"vwheel: unknown input {what!r}")
    return st


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--press", default="")
    ap.add_argument("--ids", default="1209:0001", help="VID:PID in hex")
    ap.add_argument("--ff", default="", help="declare force feedback; log its requests to this file")
    ap.add_argument("--iforce", action="store_true", help="refuse quick updates as the iforce driver does")
    ap.add_argument("cmd", nargs=argparse.REMAINDER)
    a = ap.parse_args()
    cmd = a.cmd[1:] if a.cmd[:1] == ["--"] else a.cmd
    if not cmd:
        sys.exit("vwheel: give the command after --")
    vid, pid = (int(x, 16) for x in a.ids.split(":"))
    events = parse_press(a.press)
    w = Wheel(vid, pid, bool(a.ff))
    w.iforce = a.iforce
    ff_out = open(a.ff, "w", buffering=1) if a.ff else None
    try:
        w.set(state_at([], 0))
        time.sleep(0.5)                  # udev and SDL see it before the program starts
        p = subprocess.Popen(cmd)
        t0 = time.monotonic()
        last = None
        while p.poll() is None:
            st = state_at(events, time.monotonic() - t0)
            key = repr(sorted((k, sorted(v) if isinstance(v, set) else v) for k, v in st.items()))
            if key != last:
                w.set(st)
                last = key
            if ff_out:
                w.ff_poll(ff_out, time.monotonic() - t0)
            time.sleep(0.005 if ff_out else 0.01)
        return p.returncode
    finally:
        w.close()


if __name__ == "__main__":
    sys.exit(main())
