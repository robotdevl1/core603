// SPDX-License-Identifier: MIT
// Copyright (c) 2026 robotdevl1
//
// The drive board: the cabinet's force feedback. A Z80 with its own program
// (drive_prog.bin, from the player's ROM) takes the main board's commands
// (the I/O board's port E), reads the wheel's position and drives the
// wheel's motor. Our code (MIT), written from the board's ports as TECHNICAL
// 9c describes them; Supermodel (read only) was the first description.
//
// Step 0 of the force feedback plan: the board runs and its outputs are
// recorded and decoded (Motor); its replies reach the game only with
// M3_DRIVE_REPLY=1.
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

extern "C" {
#include "z80.h"
}

namespace m3 {

class DriveBoard {
public:
    static constexpr int CPU_HZ = 8000000;       // Supermodel's; to be checked (step 0)

    // false (and no error) when the set has no drive board program
    bool load(const std::string& dir);
    bool present() const { return !prog.empty(); }
    void unload() { prog.clear(); }
    void reset();
    // the main board's command (port E): a latch, read by the Z80
    void command(uint8_t v);
    // one video frame of the board; wheel: 0x00 full left .. 0x80 .. 0xFF full right
    void run_frame(double frame_hz, uint8_t wheel);
    uint8_t reply() const { return reply_; }
    // the game cannot see the reply (the default: M3_DRIVE_REPLY off), so it
    // does not wait for the board's start-up; commands it sends then, other
    // than the start-up's own CB / C1, are held and given once the board is
    // ready, a few frames apart, as a game that saw the reply would send them
    // (TECHNICAL 9c6). Set by the main board.
    bool hold_startup = false;
    // the program's start-up is over: its reply has shown 0xCC (ready) and
    // left it (frame 649 in Daytona), or 2000 frames have passed
    bool ready() const { return ready_; }

    // the motor's last outputs (control port, data port)
    uint8_t motor_ctl = 0xff, motor_data = 0xff;
    // the motor's registers as the program last set them (TECHNICAL 9c3):
    // control 0xFE torque (data 0x80 none), 0xFB gain, 0xFC the driver's
    // shaker and centring, 0xFD not known; 0xFF motor off
    uint8_t torque_raw = 0x80, gain_raw = 0, reg_fd = 0;
    uint8_t sub[4] = {};            // the shaker's nibbles: 0xFC data with bit 2 clear, bit 3 set; bits 0-1 pick one, bits 4-7 its value
    uint8_t centre = 0;             // the driver's centring, 0 off .. 15: 0xFC data with bit 2 set, bits 3-6 (bit 7: off)
    bool idle = true;

    // the motor decoded, one video frame (TECHNICAL 9c3). Wheel convention:
    // + pushes the wheel to the right
    struct Motor {
        float torque = 0;           // -1..1, the frame's mean of the program's torque writes
        float peak = 0;             // -1..1, the frame's strongest write (jolts last a few ms)
        float gain = 0;             // 0..1, the program's gain (MOTOR POWER 80 % is 0.8)
        float centring = 0;         // 0..1, the driver's own spring (Scud's 0x1X commands; Daytona never sets it)
        float vibration = 0;        // 0..1, the driver's shaker (0x3X commands; strength a guess)
        float vib_hz = 0;           // its rate (a guess: TECHNICAL 9c3)
        bool on = false;            // the motor driven at all
    };
    Motor motor;
    uint64_t frame = 0, commands = 0;
    int print = 0;                  // M3_PRINT_DRIVE: the motor state each frame it changes
    std::vector<std::pair<uint8_t, uint8_t>>* trace = nullptr;   // tests: each (control, data) written to the motor
    int log = 0;                    // M3_DRIVEBOARD_LOG: 1 port writes when they change, 2 every one

private:
    std::vector<uint8_t> prog;
    std::array<uint8_t, 0x2000> ram{};
    z80 cpu{};
    uint8_t latch = 0xff, reply_ = 0xff;
    bool saw_ready = false, ready_ = false;
    std::deque<uint8_t> held;       // commands held during the start-up (hold_startup)
    int held_gap = 0;               // frames until the next held command goes into the latch
    uint8_t wheel_pos = 0x80;
    uint8_t adc_port = 0;           // the ADC channel asked for (0x24-0x27) and the bit to give
    int adc_bit = 0;
    uint8_t dip1 = 0xcf, dip2 = 0xff;
    // the Z80 CTC: four channels. On this board channel 0 runs from the clock
    // and channel 1 counts its zeros (its trigger wired to channel 0's
    // output; the program sets it so); channel 1's zero is the NMI
    struct Ctc {
        uint8_t control = 0, tc = 0;
        bool tc_next = false, running = false;
        long left = 0;              // timer: cycles to the next zero; counter: pulses
        bool counter() const { return control & 0x40; }
        long reload() const { return counter() ? (tc ? tc : 256) : long((control & 0x20) ? 256 : 16) * (tc ? tc : 256); }
    };
    void ctc_pulse(int ch);         // a counting channel's trigger
    Ctc ctc[4];
    std::array<int, 256> last_out;  // the log: the last value written to each port
    std::array<bool, 256> seen_in{};   // the log: unknown ports read
    double cycle_acc = 0;
    int t_sum = 0, t_n = 0, t_peak = 0;   // this frame's torque writes (signed, -128..127)
    void decode();
    void ctc_write(int ch, uint8_t v);
    static uint8_t mem_r(void* u, uint16_t a);
    static void mem_w(void* u, uint16_t a, uint8_t v);
    static uint8_t port_r(z80* z, uint8_t p);
    static void port_w(z80* z, uint8_t p, uint8_t v);
};

} // namespace m3
