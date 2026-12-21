// The DSB2 music board (see dsb2.h).
#include "dsb2.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

extern "C" {
#include "m68k.h"
}

namespace m3 {

namespace {
bool read_all(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
const bool log_dsb = getenv("M3_LOG_DSB") != nullptr;
}

bool Dsb2::load(const std::string& dir) {
    prog.clear();
    mpeg.reset();
    if (!read_all(dir + "/dsb_prog.bin", prog) || !mpeg.open(dir + "/dsb_mpeg.bin") || prog.size() < 0x400) {
        prog.clear();
        mpeg.reset();
        return false;
    }
    decoder = std::make_unique<mpeg_audio>(mpeg.data(), mpeg_audio::L2, false, 0);
    return true;
}

void Dsb2::reset() {
    if (!present()) return;
    std::lock_guard<std::recursive_mutex> l(m68k_lock());
    std::fill(ram.begin(), ram.end(), 0);
    serial.clear();
    timed.clear();
    rx_ready = false;
    byte_timer = 0;
    timer_irq = false;
    timer_acc = cycle_acc = 0;
    clock = 0;
    cmd = IDLE;
    start = end = mp_start = mp_end = 0;
    loop_start = loop_end = 0;
    playing = false;
    player = 5;
    std::fill(std::begin(vol_b), std::end(vol_b), 0xfe);   // until the program sets them
    std::fill(std::begin(vol_a), std::end(vol_a), 0xfe);
    frame_samples = frame_pos = 0;
    resample_acc = 0;
    cur[0] = cur[1] = nxt[0] = nxt[1] = 0;
    decoder->clear();
    M68kBus* was = g_m68k_bus;
    std::vector<uint8_t> other(m68k_context_size());
    if (was) m68k_get_context(other.data());
    g_m68k_bus = this;
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_pulse_reset();
    cpu_context.resize(m68k_context_size());
    m68k_get_context(cpu_context.data());
    if (was) { m68k_set_context(other.data()); g_m68k_bus = was; }
}

void Dsb2::play_track(int n) {
    reset();
    for (uint8_t b : {uint8_t(0xae), uint8_t(0x10), uint8_t(n)}) timed.push_back({uint64_t(OUT_RATE), b});
    asked_at = OUT_RATE;
}

void Dsb2::update_irq() {
    m68k_set_irq(timer_irq ? 2 : rx_ready ? 1 : 0);
}

int Dsb2::int_ack(int level) {
    if (level == 2) timer_irq = false;   // MAME's HOLD_LINE: cleared when taken
    update_irq();
    return int(0xffffffffu);             // autovector
}

// the next decoded sample at the stream's own rate (silence when stopped)
bool Dsb2::next_sample(int16_t s[2]) {
    while (frame_pos >= frame_samples) {
        if (!playing) { s[0] = s[1] = 0; return false; }
        int rate = 0, ch = 0, n = 0;
        if (!decoder->decode_buffer(pos_bits, int(mp_end) * 8, frame_buf, n, rate, ch) || n <= 0) {
            // the end of the stream: on from its loop start if the program set
            // one, else stop (a loop that decodes nothing stops too)
            if (loop_end > loop_start && frame_since_loop) {
                pos_bits = int(loop_start) * 8;
                mp_end = loop_end;
                frame_since_loop = false;
                loops++;
                if (log_dsb) fprintf(stderr, "dsb2: loop %06x-%06x\n", loop_start, loop_end);
            } else playing = false;
            continue;
        }
        frames_decoded++;
        frame_since_loop = true;
        frame_samples = n;
        frame_pos = 0;
        frame_rate = rate > 0 ? rate : 32000;
        frame_channels = ch > 0 ? ch : 2;
    }
    if (frame_channels == 2) { s[0] = frame_buf[frame_pos * 2]; s[1] = frame_buf[frame_pos * 2 + 1]; }
    else s[0] = s[1] = frame_buf[frame_pos];
    frame_pos++;
    return true;
}

void Dsb2::run(int n, std::vector<int16_t>& out, size_t first) {
    if (!present()) return;
    // the shared 68000 core: swap our context in for the run
    std::lock_guard<std::recursive_mutex> l(m68k_lock());
    M68kBus* was = g_m68k_bus;
    std::vector<uint8_t> other;
    if (was != this) {
        other.resize(m68k_context_size());
        if (was) m68k_get_context(other.data());
        g_m68k_bus = this;
        m68k_set_context(cpu_context.data());
    }
    const double cycles_per_out = double(CPU_HZ) / OUT_RATE;
    const double byte_samples = OUT_RATE / 3125.0;
    static const double dump_at = getenv("M3_DSB_RAM_AT") ? atof(getenv("M3_DSB_RAM_AT")) : -1;   // debug: RAM at this time to out/dsb2_ram_ours.bin
    for (int i = 0; i < n; i++, clock++) {
        if (dump_at >= 0 && clock == uint64_t(dump_at * OUT_RATE)) {
            if (FILE* f = fopen("out/dsb2_ram_ours.bin", "wb")) { fwrite(ram.data(), 1, ram.size(), f); fclose(f); }
        }
        while (!timed.empty() && clock >= timed.front().first) { serial.push_back(timed.front().second); timed.pop_front(); }
        // the serial line: one byte per 320 us, kept until the program reads it
        byte_timer -= 1;
        if (!serial.empty() && !rx_ready && byte_timer <= 0) {
            rx_data = serial.front();
            serial.pop_front();
            rx_ready = true;
            bytes_in++;
            if (log_dsb) fprintf(stderr, "dsb2: rx %02x (%.3f s)\n", rx_data, double(clock) / OUT_RATE);
            byte_timer = byte_samples;
            update_irq();
        }
        // the 1 kHz timer
        timer_acc += 1000.0 / OUT_RATE;
        if (timer_acc >= 1) { timer_acc -= 1; timer_irq = true; update_irq(); }
        cycle_acc += cycles_per_out;
        int c = int(cycle_acc);
        cycle_acc -= c;
        if (c > 0) cycle_acc += c - m68k_execute(c);   // overshoot carried over
        // the decoded stream, linearly resampled to 44.1 kHz
        resample_acc += double(frame_rate) / OUT_RATE;
        while (resample_acc >= 1) {
            resample_acc -= 1;
            cur[0] = nxt[0]; cur[1] = nxt[1];
            next_sample(nxt);
        }
        size_t o = (first + size_t(i)) * 2;
        if (o + 1 >= out.size()) continue;
        // the player's volumes: front and rear pairs (4: B0/A1, B4/A5;
        // 5: B2/A3, B6/A7); we have two speakers, so the louder of each side
        const int r = player == 4 ? 0 : 2;
        const double gain[2] = {std::max(vol_b[r], vol_b[r + 4]) / 254.0, std::max(vol_a[r + 1], vol_a[r + 5]) / 254.0};
        if (swapping) { swap_gain = float(std::min(std::max(gain[0], gain[1]), 1.0)); continue; }   // another board plays it
        for (int k = 0; k < 2; k++) {
            double v = (cur[k] + (nxt[k] - cur[k]) * resample_acc) * std::min(gain[k], 1.0);
            out[o + k] = int16_t(std::clamp(int(out[o + k] + v * volume * MIX), -32768, 32767));
        }
    }
    if (was != this) {
        m68k_get_context(cpu_context.data());
        if (was) m68k_set_context(other.data());
        g_m68k_bus = was;
    }
}

// The MPEG FIFO (MAME's commands, plus what the log of a race shows):
// 0x14/0x15 + 3 bytes = start address, 0x24/0x25 + 3 = end, 0x74/0x75 =
// play, 0x84/0x85 = stop; the low bit is the player (4 or 5; one stream
// plays at a time here, as in MAME). A start written for the player that
// is playing is its loop: at the end it goes on from
// there to the end address (the music's intro plays once). 0xA0-0xA7 and
// 0xB0-0xB7 + 1 byte = volumes, right and left (linear, 0xFE loudest; the
// game fades by steps of 0x10). 0x64/0x65 (before a play) are not known.
// TECHNICAL.md 6.
void Dsb2::fifo_w(uint8_t v) {
    if (log_dsb) fprintf(stderr, "dsb2: fifo %02x (%.3f s)\n", v, double(clock) / OUT_RATE);
    switch (cmd) {
    case START_HI: start = (start & 0x00ffff) | uint32_t(v) << 16; cmd = START_MD; return;
    case START_MD: start = (start & 0xff00ff) | uint32_t(v) << 8; cmd = START_LO; return;
    case START_LO:
        start = (start & 0xffff00) | v;
        mp_start = start;
        cmd = IDLE;
        if (playing && start_player == player) { loop_start = start; loop_end = mp_end; }
        return;
    case END_HI: end = (end & 0x00ffff) | uint32_t(v) << 16; cmd = END_MD; return;
    case END_MD: end = (end & 0xff00ff) | uint32_t(v) << 8; cmd = END_LO; return;
    case END_LO: end = (end & 0xffff00) | v; mp_end = end; cmd = IDLE; return;
    case VOLUME:
        if (vol_reg & 8) vol_b[vol_reg & 7] = v; else vol_a[vol_reg & 7] = v;
        cmd = IDLE;
        return;
    case IDLE: break;
    }
    if ((v & 0xf0) == 0xa0 || (v & 0xf0) == 0xb0) {
        if ((v & 0x0f) < 8) { vol_reg = (v & 7) | ((v & 0x10) ? 8 : 0); cmd = VOLUME; }
        return;
    }
    switch (v & 0xfe) {
    case 0x14: cmd = START_HI; start_player = 4 + (v & 1); break;
    case 0x24: cmd = END_HI; break;
    case 0x74: {
        uint32_t s = mp_start & 0xffffff, e = mp_end & 0xffffff;
        if (s >= mpeg.size() || e > mpeg.size() || e <= s) { playing = false; break; }   // MAME's guard
        last_start = s; last_end = e;
        pos_bits = int(s) * 8;
        playing = true;
        player = 4 + (v & 1);
        loop_start = loop_end = 0;
        frame_samples = frame_pos = 0;
        frame_since_loop = false;
        swapping = (swap_start && s == swap_start) || (swap_select && s == swap_select);
        plays++;
        if (log_dsb) fprintf(stderr, "dsb2: play %06x-%06x (player %d)\n", s, e, player);
        break;
    }
    case 0x84:
        if (playing && 4 + (v & 1) != player) break;   // the other player: not this stream
        playing = false;
        swapping = false;
        frame_samples = frame_pos = 0;
        stops++;
        if (log_dsb) fprintf(stderr, "dsb2: stop\n");
        break;
    }
}

// 68000 map (MAME's dsb2_map): 0x000000 program (128 KB), 0xC00000 i8251
// (odd bytes: +1 data, +3 status/control), 0xD00001 system control,
// 0xE00003 MPEG fifo, 0xE80001 MPEG status (1), 0xF00000 RAM (128 KB)
uint8_t Dsb2::read8(uint32_t a) {
    a &= 0xffffff;
    if (a < 0x20000) return a < prog.size() ? prog[a] : 0;
    if (a >= 0xf00000 && a < 0xf20000) return ram[a - 0xf00000];
    if (a == 0xc00001) {
        rx_ready = false;
        update_irq();
        return rx_data;
    }
    if (a == 0xc00003) return uint8_t(0x85 | (rx_ready ? 0x02 : 0));   // TxRDY TxEMPTY DSR (+RxRDY)
    if (a == 0xe80001) return 0x01;
    return 0;
}

uint16_t Dsb2::read16(uint32_t a) {
    a &= 0xffffff;
    if (a < 0x20000) return a + 1 < prog.size() ? uint16_t(prog[a] << 8 | prog[a + 1]) : 0;
    if (a >= 0xf00000 && a < 0xf20000) return uint16_t(ram[a - 0xf00000] << 8 | ram[a - 0xf00000 + 1]);
    return uint16_t(read8(a) << 8 | read8(a + 1));
}

void Dsb2::write8(uint32_t a, uint8_t v) {
    a &= 0xffffff;
    if (a >= 0xf00000 && a < 0xf20000) { ram[a - 0xf00000] = v; return; }
    if (a == 0xe00003) { fifo_w(v); return; }
    if (a == 0xd00001 && log_dsb) fprintf(stderr, "dsb2: control %02x (%.3f s)\n", v, double(clock) / OUT_RATE);
    if (a == 0xc00003 && log_dsb) fprintf(stderr, "dsb2: uart control %02x (%.3f s)\n", v, double(clock) / OUT_RATE);
    // 0xC00001/3 (transmit, mode/command) and 0xD00001 (bank, <= 16 MB here): nothing to do
}

void Dsb2::write16(uint32_t a, uint16_t v) {
    a &= 0xffffff;
    if (a >= 0xf00000 && a < 0xf20000) { ram[a - 0xf00000] = uint8_t(v >> 8); ram[a - 0xf00000 + 1] = uint8_t(v); return; }
    write8(a + 1, uint8_t(v));   // byte-wide devices sit on the low byte
}

} // namespace m3
