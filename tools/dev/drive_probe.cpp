// SPDX-License-Identifier: MIT
// Copyright (c) 2026 robotdevl1
//
// The drive board alone: boots its program as the game does, puts it in the
// race mode, then sends one command and prints what the program does with
// the motor (TECHNICAL 9c3). A developer's tool; build:
//   gcc -O2 -c build/_deps/z80core-src/z80.c -o build/z80_probe.o
//   g++ -O2 -std=c++17 -Icore/src/core/board -Ibuild/_deps/z80core-src core/tools/dev/drive_probe.cpp \
//       core/src/core/board/drive_board.cpp build/z80_probe.o -o build/drive_probe
//   build/drive_probe data/<set> [WHEEL] [CMD...]   (no CMD: every 0x00-0xAF)
// (from a game's folder, its core603 in core/, after its build)
#include "drive_board.h"
#include <cstdio>
#include <cstdlib>
#include <map>

using namespace m3;
static const double HZ = 57.524;

static void frames(DriveBoard& d, int n, uint8_t wheel) { for (int i = 0; i < n; i++) d.run_frame(HZ, wheel); }

// the game's start (TECHNICAL 9c2): 0xCB, 0xC1, ready, coin 0xC2 / 0xC4, race 0xC6 / 0xC7
static void boot(DriveBoard& d, uint8_t wheel) {
    d.reset();
    frames(d, 217, 0x80); d.command(0xcb);
    frames(d, 47, 0x80); d.command(0xc1);
    for (int i = 0; i < 2000 && d.reply() != 0xcc; i++) frames(d, 1, 0x80);
    frames(d, 60, 0x80); d.command(0xc2);
    frames(d, 3, 0x80); d.command(0xc4);
    frames(d, 60, 0x80); d.command(0x73);
    frames(d, 4, 0x80); d.command(0xc6);
    frames(d, 60, 0x80); d.command(0xc7);
    frames(d, 30, wheel); d.command(0x17);
    frames(d, 30, wheel);
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "drive_probe SETDIR [WHEEL] [CMD...]\n"); return 1; }
    DriveBoard d;
    if (!d.load(argv[1])) { fprintf(stderr, "no drive_prog.bin\n"); return 1; }
    const uint8_t wheel = argc > 2 ? uint8_t(strtoul(argv[2], nullptr, 0)) : 0x60;
    std::vector<int> cmds;
    for (int i = 3; i < argc; i++) cmds.push_back(int(strtoul(argv[i], nullptr, 0)));
    if (cmds.empty()) for (int c = 0; c < 0xb0; c++) cmds.push_back(c);
    std::vector<std::pair<uint8_t, uint8_t>> tr;
    d.trace = &tr;
    for (int c : cmds) {
        boot(d, wheel);
        const uint8_t t0 = d.torque_raw, g0 = d.gain_raw;
        tr.clear();
        d.command(uint8_t(c));
        frames(d, 40, wheel);
        // the torque's range over the 40 frames, the gain, the other registers written
        int lo = 255, hi = 0; std::map<int, int> n;
        std::string other;
        for (auto [ctl, v] : tr) {
            if (ctl == 0xfe) { lo = std::min(lo, int(v)); hi = std::max(hi, int(v)); }
            else if (ctl != 0xfd || v) { char b[16]; snprintf(b, sizeof b, " %02x:%02x", ctl, v); if (other.size() < 120) other += b; }
            n[ctl]++;
        }
        printf("cmd %02x: torque %02x -> %02x (%02x-%02x) gain %02x -> %02x%s%s\n", c, t0, d.torque_raw,
               lo == 255 ? 0 : lo, hi, g0, d.gain_raw, d.idle ? " idle" : "", other.c_str());
    }
}
