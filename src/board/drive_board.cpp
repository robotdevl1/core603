// SPDX-License-Identifier: MIT
// Copyright (c) 2026 robotdevl1
// The drive board (see drive_board.h; TECHNICAL 9c).
#include "drive_board.h"
#include <cstdio>
#include <cstdlib>

namespace m3 {

bool DriveBoard::load(const std::string& dir) {
    prog.clear();
    FILE* f = fopen((dir + "/drive_prog.bin").c_str(), "rb");
    if (!f) return false;
    prog.resize(0x10000);
    size_t n = fread(prog.data(), 1, prog.size(), f);
    fclose(f);
    if (n == 0) { prog.clear(); return false; }
    prog.resize(n);
    if (const char* l = getenv("M3_DRIVE_LOG")) log = atoi(l) > 0 ? atoi(l) : 1;
    return true;
}

void DriveBoard::reset() {
    ram.fill(0);
    for (Ctc& c : ctc) c = Ctc{};
    last_out.fill(-1);
    seen_in.fill(false);
    latch = reply_ = 0xff;
    motor_ctl = motor_data = 0xff;
    adc_port = 0; adc_bit = 0;
    cycle_acc = 0;
    frame = commands = 0;
    z80_init(&cpu);
    cpu.read_byte = mem_r;
    cpu.write_byte = mem_w;
    cpu.port_in = port_r;
    cpu.port_out = port_w;
    cpu.userdata = this;
}

void DriveBoard::command(uint8_t v) {
    if (log && v != latch) printf("drive: cmd %02x frame %llu\n", v, (unsigned long long)frame);
    latch = v;
    commands++;
}

// ROM below 0xE000 (the program, 64 KB at most), RAM 0xE000-0xFFFF
uint8_t DriveBoard::mem_r(void* u, uint16_t a) {
    auto* d = static_cast<DriveBoard*>(u);
    if (a >= 0xe000) return d->ram[a - 0xe000];
    return a < d->prog.size() ? d->prog[a] : 0xff;
}

void DriveBoard::mem_w(void* u, uint16_t a, uint8_t v) {
    auto* d = static_cast<DriveBoard*>(u);
    if (a >= 0xe000) d->ram[a - 0xe000] = v;
}

uint8_t DriveBoard::port_r(z80* z, uint8_t p) {
    auto* d = static_cast<DriveBoard*>(z->userdata);
    switch (p) {
    case 0x20: return d->dip1;
    case 0x21: return d->dip2;
    case 0x24: case 0x25: case 0x26: case 0x27: {
        // the ADC, a bit at a time from the top after the channel is chosen;
        // channel 2 (0x25) the wheel, 3 a deluxe seat's bank (centred), 1 and 4 nothing
        if (p != d->adc_port || d->adc_bit <= 0) return 0xff;
        const uint8_t v = p == 0x25 ? d->wheel_pos : p == 0x26 ? 0x80 : 0x00;
        d->adc_bit--;
        return (v >> d->adc_bit) & 1;
    }
    case 0x28: return d->latch;     // the main board's command
    case 0x2c: return 0x00;         // the motor's error lines: none
    default:
        if (d->log && !d->seen_in[p]) { printf("drive: in %02x? frame %llu\n", p, (unsigned long long)d->frame); d->seen_in[p] = true; }
        return 0xff;
    }
}

void DriveBoard::port_w(z80* z, uint8_t p, uint8_t v) {
    auto* d = static_cast<DriveBoard*>(z->userdata);
    if (d->log >= 2 || (d->log && d->last_out[p] != v))
        printf("drive: out %02x = %02x frame %llu\n", p, v, (unsigned long long)d->frame);
    d->last_out[p] = v;
    switch (p) {
    case 0x10: case 0x11: case 0x12: case 0x13: d->ctc_write(p & 3, v); break;
    case 0x24: case 0x25: case 0x26: case 0x27: d->adc_port = p; d->adc_bit = 8; break;
    case 0x29: d->reply_ = v; break;
    case 0x2a: d->motor_data = v; break;
    case 0x2e: d->motor_ctl = v; break;
    default: break;                 // 7-segment displays (0x20-0x23), lamps, watchdog (0xF0, 0xF1)
    }
}

// the Z80 CTC's channel words (Zilog's CTC): a control word has bit 0 set
// (bit 7 interrupt, bit 6 counter mode, bit 5 prescaler 256, bit 2 a time
// constant follows, bit 1 reset); a word with bit 0 clear is the vector
void DriveBoard::ctc_write(int ch, uint8_t v) {
    Ctc& c = ctc[ch];
    if (c.tc_next) {
        c.tc = v;
        c.tc_next = false;
        c.running = true;           // timer mode at once (trigger bit not used here), counter mode on its pulses
        c.left = c.reload();
        return;
    }
    if (!(v & 1)) return;           // the interrupt vector (channel 0)
    c.control = v;
    if (v & 0x04) c.tc_next = true;
    if (v & 0x02) c.running = false;
}

void DriveBoard::ctc_pulse(int ch) {
    if (ch > 3) return;
    Ctc& c = ctc[ch];
    if (!c.running || !c.counter()) return;
    if (--c.left > 0) return;
    c.left = c.reload();
    if (ch == 1) z80_gen_nmi(&cpu);
    ctc_pulse(ch + 1);
}

void DriveBoard::run_frame(double frame_hz, uint8_t wheel) {
    if (!present()) return;
    wheel_pos = wheel;
    cycle_acc += double(CPU_HZ) / frame_hz;
    while (cycle_acc > 0) {
        const unsigned long before = cpu.cyc;
        z80_step(&cpu);
        const long used = long(cpu.cyc - before);
        cycle_acc -= double(used);
        for (int ch = 0; ch < 4; ch++) {
            Ctc& t = ctc[ch];
            if (!t.running || t.counter()) continue;
            t.left -= used;
            while (t.left <= 0) {
                t.left += t.reload();
                if (ch == 1) z80_gen_nmi(&cpu);
                ctc_pulse(ch + 1);
            }
        }
    }
    frame++;
}

} // namespace m3
