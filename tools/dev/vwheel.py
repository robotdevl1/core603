#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 robotdevl1
"""A virtual racing wheel (Linux uinput) driven by a timeline, for testing
the program's wheel support without one (TECHNICAL 9b4).

  vwheel.py --press "1-2:steer=0.5,3-4:gas,5:up" -- build/cab603 ARGS...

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
"""
import argparse, fcntl, os, struct, subprocess, sys, time

EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
ABS_X, ABS_Y, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y = 0, 1, 2, 5, 0x10, 0x11
BTN_FIRST, NBTN = 0x120, 16          # BTN_TRIGGER .. BTN_DEAD: SDL's jbutton0..15
UI_SET_EVBIT, UI_SET_KEYBIT, UI_SET_ABSBIT = 0x40045564, 0x40045565, 0x40045567
UI_DEV_CREATE, UI_DEV_DESTROY = 0x5501, 0x5502
BUTTONS = {"up": 4, "down": 5, "start": 9, "view": 10, "coin": 11,
           "gear1": 12, "gear2": 13, "gear3": 14, "gear4": 15}
HATS = {"up": (0, -1), "down": (0, 1), "left": (-1, 0), "right": (1, 0)}
AXES = {ABS_X: (0, 65535), ABS_Y: (0, 255), ABS_Z: (0, 255), ABS_RZ: (0, 255),
        ABS_HAT0X: (-1, 1), ABS_HAT0Y: (-1, 1)}


class Wheel:
    def __init__(self, vid, pid):
        self.fd = os.open("/dev/uinput", os.O_WRONLY | os.O_NONBLOCK)
        fcntl.ioctl(self.fd, UI_SET_EVBIT, EV_KEY)
        fcntl.ioctl(self.fd, UI_SET_EVBIT, EV_ABS)
        for i in range(NBTN):
            fcntl.ioctl(self.fd, UI_SET_KEYBIT, BTN_FIRST + i)
        absmax = [0] * 64; absmin = [0] * 64
        for a, (lo, hi) in AXES.items():
            fcntl.ioctl(self.fd, UI_SET_ABSBIT, a)
            absmin[a], absmax[a] = lo, hi
        dev = struct.pack("80sHHHHI", b"Cab603 virtual wheel", 3, vid, pid, 1, 0)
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
    ap.add_argument("cmd", nargs=argparse.REMAINDER)
    a = ap.parse_args()
    cmd = a.cmd[1:] if a.cmd[:1] == ["--"] else a.cmd
    if not cmd:
        sys.exit("vwheel: give the command after --")
    vid, pid = (int(x, 16) for x in a.ids.split(":"))
    events = parse_press(a.press)
    w = Wheel(vid, pid)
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
            time.sleep(0.01)
        return p.returncode
    finally:
        w.close()


if __name__ == "__main__":
    sys.exit(main())
