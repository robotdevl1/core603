// SPDX-License-Identifier: MIT
// Copyright (c) 2026 robotdevl1
// The drive board (see drive_board.h; TECHNICAL 9c).
#include "drive_board.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>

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
    print = getenv("M3_PRINT_DRIVE") ? 1 : 0;
    if (const char* l = getenv("M3_DRIVEBOARD_LOG")) log = atoi(l) > 0 ? atoi(l) : 1;
    return true;
}

void DriveBoard::reset() {
    ram.fill(0);
    for (Ctc& c : ctc) c = Ctc{};
    last_out.fill(-1);
    seen_in.fill(false);
    latch = reply_ = 0xff;
    saw_ready = ready_ = false;
    held.clear();
    held_gap = 0;
    motor_ctl = motor_data = 0xff;
    torque_raw = 0x80; gain_raw = reg_fd = 0; idle = true;
    for (uint8_t& s : sub) s = 0;
    centre = 0;
    motor = Motor{};
    t_sum = t_n = t_peak = 0;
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
    commands++;
    // a game that does not see the reply: hold what comes before the board is
    // ready (TECHNICAL 9c6), and what comes after while older ones still wait
    if (hold_startup && ((!ready_ && v != 0xcb && v != 0xc1) || !held.empty())) {
        if ((held.empty() || held.back() != v) && held.size() < 64) {
            held.push_back(v);
            if (log) printf("drive: cmd %02x held frame %llu\n", v, (unsigned long long)frame);
        }
        return;
    }
    if (log && v != latch) printf("drive: cmd %02x frame %llu\n", v, (unsigned long long)frame);
    latch = v;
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
    case 0x2a:
        d->motor_data = v;
        if (d->trace) d->trace->push_back({d->motor_ctl, v});
        switch (d->motor_ctl) {
        case 0xfe: {
            d->torque_raw = v; d->idle = false;
            const int t = 0x80 - int(v);            // below 0x80 pushes right (TECHNICAL 9c3)
            d->t_sum += t; d->t_n++;
            if (std::abs(t) > std::abs(d->t_peak)) d->t_peak = t;
            break;
        }
        case 0xfb: d->gain_raw = v; break;
        case 0xfc:
            // bit 2: the centring, its strength in bits 3-6 (Scud's table
            // 0x0C-0x7C), 0xFC (bit 7) off: TECHNICAL 9c5. Else the shaker's
            // nibbles (bit 3 set); 0x00 (Daytona's springs) taken as off too
            if (v & 0x04) d->centre = (v & 0x80) ? 0 : (v >> 3) & 0x0f;
            else if (v & 0x08) d->sub[v & 3] = v >> 4;
            else if (v == 0x00) d->centre = 0;
            break;
        case 0xfd: d->reg_fd = v; break;
        case 0xff: d->idle = true; d->torque_raw = 0x80; break;
        default: break;
        }
        break;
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

// the frame's motor writes in the player's terms (TECHNICAL 9c3)
void DriveBoard::decode() {
    Motor m;
    m.on = !idle;
    if (t_n) {
        m.torque = float(t_sum) / float(t_n) / 128.0f;
        m.peak = float(t_peak) / 128.0f;
    } else if (!idle) {
        m.torque = m.peak = float(0x80 - int(torque_raw)) / 128.0f;
    }
    // gain: bit 7 on, the low 7 bits the level (0x2X: 0x85..0xE5, 0xE5 the
    // 80 % top MOTOR POWER gives; 0xFF before a race)
    m.gain = (gain_raw & 0x80) ? float(gain_raw & 0x7f) / 127.0f : 0.0f;
    m.centring = float(centre) / 15.0f;
    // the shaker: sub-registers 0-1 and 2-3 each make a byte (0x0E-0x12,
    // 0x0A-0x12); 0x30 zeroes them. Read here (a guess) as strength from the
    // second byte (its five levels), rate as if the two were times on and
    // off in the board's 2 ms ticks
    const int a = sub[1] << 4 | sub[0], b = sub[3] << 4 | sub[2];
    if (a && b) {
        m.vibration = std::min(1.0f, float(b) / 18.0f);
        m.vib_hz = 1000.0f / (2.0f * float(a + b));
    }
    if (!m.on) m.torque = m.peak = m.vibration = 0;
    motor = m;
}

void DriveBoard::run_frame(double frame_hz, uint8_t wheel) {
    if (!present()) return;
    wheel_pos = wheel;
    t_sum = t_n = t_peak = 0;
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
    decode();
    // the start-up: the reply counts 0xCF down to 0xCC, then leaves it when
    // the program takes commands (a command before then is lost: 9c6)
    if (!ready_) {
        if (reply_ == 0xcc) saw_ready = true;
        else if (saw_ready || frame >= 2000) ready_ = true;
    }
    if (ready_ && !held.empty() && --held_gap <= 0) {
        latch = held.front();
        held.pop_front();
        held_gap = 3;   // the game's own spacing (C2, then C4 three frames later)
        if (log) printf("drive: cmd %02x (held) frame %llu\n", latch, (unsigned long long)frame);
    }
    if (print) {
        static std::string last;
        char b[160];
        snprintf(b, sizeof b, "wheel %02x torque %+.2f peak %+.2f gain %.2f centring %.2f vibration %.2f %.0f Hz%s",
                 wheel, motor.torque, motor.peak, motor.gain, motor.centring, motor.vibration, motor.vib_hz,
                 motor.on ? "" : " off");
        if (b != last) { printf("drive: frame %llu %s\n", (unsigned long long)frame, b); last = b; }
    }
    frame++;
}

} // namespace m3
