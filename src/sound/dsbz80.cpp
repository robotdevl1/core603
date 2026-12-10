// The DSBZ80 music board (see dsbz80.h).
#include "dsbz80.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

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

bool DsbZ80::load(const std::string& dir) {
    prog.clear();
    mpeg.clear();
    if (!read_all(dir + "/dsb_prog.bin", prog) || !read_all(dir + "/dsb_mpeg.bin", mpeg) || prog.size() < 0x8000) {
        prog.clear();
        mpeg.clear();
        return false;
    }
    decoder = std::make_unique<mpeg_audio>(mpeg.data(), mpeg_audio::L2, false, 0);
    return true;
}

void DsbZ80::reset() {
    if (!present()) return;
    std::fill(ram.begin(), ram.end(), 0);
    serial.clear();
    timed.clear();
    asked_at = 0;
    rx_ready = false;
    byte_timer = cycle_acc = 0;
    clock = 0;
    start = end = mp_start = mp_end = lp_start = lp_end = 0;
    state = 0;
    vol = 0x7f;
    pan = 0;
    frame_samples = frame_pos = 0;
    resample_acc = 0;
    cur[0] = cur[1] = nxt[0] = nxt[1] = 0;
    decoder->clear();
    z80_init(&cpu);
    cpu.read_byte = mem_r;
    cpu.write_byte = mem_w;
    cpu.port_in = port_r;
    cpu.port_out = port_w;
    cpu.userdata = this;
}

void DsbZ80::play_track(int n) {
    reset();
    for (uint8_t b : {uint8_t(0xaf), uint8_t(0x6f), uint8_t(n)}) timed.push_back({uint64_t(OUT_RATE) * 3 / 2, b});
    asked_at = uint64_t(OUT_RATE) * 3 / 2;
}

// Z80 map (MAME's dsbz80_map): 0x0000-0x7FFF the program's first 32 KB, 0x8000-0xFFFF RAM
uint8_t DsbZ80::mem_r(void* u, uint16_t a) {
    auto* d = static_cast<DsbZ80*>(u);
    return a < 0x8000 ? d->prog[a] : d->ram[a - 0x8000];
}

void DsbZ80::mem_w(void* u, uint16_t a, uint8_t v) {
    if (a >= 0x8000) static_cast<DsbZ80*>(u)->ram[a - 0x8000] = v;
}

// I/O (MAME's dsbz80io_map, low 8 bits): 0xE0 trigger, 0xE2-0xE4 start
// (read: the playing position, bytes), 0xE5-0xE7 end, 0xE8 volume, 0xE9
// stereo, 0xF0/0xF1 i8251 data / status
uint8_t DsbZ80::port_r(z80* z, uint8_t p) {
    auto* d = static_cast<DsbZ80*>(z->userdata);
    switch (p) {
    case 0xe2: case 0xe3: case 0xe4: {
        uint32_t pos = uint32_t(d->pos_bits) >> 3;
        return uint8_t(pos >> (8 * (0xe4 - p)));
    }
    case 0xf0: d->rx_ready = false; z->int_pending = false; return d->rx_data;
    case 0xf1: return uint8_t(0x85 | (d->rx_ready ? 0x02 : 0));   // TxRDY TxEMPTY DSR (+RxRDY)
    }
    return 0xff;
}

void DsbZ80::port_w(z80* z, uint8_t p, uint8_t v) {
    auto* d = static_cast<DsbZ80*>(z->userdata);
    if (log_dsb && p >= 0xe0 && p <= 0xe9) fprintf(stderr, "dsbz80: out %02x = %02x (%.3f s)\n", p, v, double(d->clock) / OUT_RATE);
    switch (p) {
    case 0xe0:
        // 0 stop, 1 play once, 2 play and loop (from the start address)
        d->state = v;
        d->frame_samples = d->frame_pos = 0;
        if (v == 0) { d->stops++; break; }
        if (v == 1 || v == 2) {
            d->pos_bits = int(d->mp_start) * 8;
            d->last_start = d->mp_start;
            d->last_end = d->mp_end;
            d->plays++;
        }
        break;
    case 0xe2: case 0xe3: case 0xe4: case 0xe5: case 0xe6: case 0xe7: {
        // a byte of the start or end address; the low byte completes it.
        // Written while playing, it is latched for the loop (MAME's note)
        const bool is_end = p >= 0xe5;
        uint32_t& r = is_end ? d->end : d->start;
        const int sh = 8 * ((is_end ? 0xe7 : 0xe4) - p);
        r = (r & ~(0xffu << sh)) | uint32_t(v) << sh;
        if (sh == 0) {
            if (d->state == 0) (is_end ? d->mp_end : d->mp_start) = r;
            else (is_end ? d->lp_end : d->lp_start) = r;
        }
        break;
    }
    case 0xe8: d->vol = ~v & 0x7f; break;   // the top bit's use is not known (MAME)
    case 0xe9: d->pan = v & 3; break;      // 0 stereo, 1 left on both, 2 right on both
    }
}

// the next decoded sample at the stream's own rate (silence when stopped)
bool DsbZ80::next_sample(int16_t s[2]) {
    while (frame_pos >= frame_samples) {
        if (state == 0) { s[0] = s[1] = 0; return false; }
        int rate = 0, ch = 0, n = 0;
        if (uint32_t(mp_end) > mpeg.size() ||
            !decoder->decode_buffer(pos_bits, int(mp_end) * 8, frame_buf, n, rate, ch) || n <= 0) {
            // the stream's end: a looping one goes on from the latched loop
            // start (and end, if one was written); a loop that decodes
            // nothing stops (MAME)
            if (state == 2 && pos_bits != int(lp_start) * 8) {
                pos_bits = int(lp_start) * 8;
                if (lp_end) mp_end = lp_end;
                loops++;
                if (log_dsb) fprintf(stderr, "dsbz80: loop %06x-%06x\n", lp_start, mp_end);
            } else state = 0;
            continue;
        }
        frames_decoded++;
        frame_samples = n;
        frame_pos = 0;
        frame_rate = rate > 0 ? rate : 32000;
        frame_channels = ch > 0 ? ch : 2;
    }
    if (frame_channels == 2) { s[0] = frame_buf[frame_pos * 2]; s[1] = frame_buf[frame_pos * 2 + 1]; }
    else s[0] = s[1] = frame_buf[frame_pos];
    if (pan == 1) s[1] = s[0];
    else if (pan == 2) s[0] = s[1];
    frame_pos++;
    return true;
}

void DsbZ80::run(int n, std::vector<int16_t>& out, size_t first) {
    if (!present()) return;
    const double cycles_per_out = double(CPU_HZ) / OUT_RATE;
    const double byte_samples = OUT_RATE / 3125.0;
    for (int i = 0; i < n; i++, clock++) {
        while (!timed.empty() && clock >= timed.front().first) { serial.push_back(timed.front().second); timed.pop_front(); }
        // the serial line: one byte per 320 us, kept until the program reads it
        byte_timer -= 1;
        if (!serial.empty() && !rx_ready && byte_timer <= 0) {
            rx_data = serial.front();
            serial.pop_front();
            rx_ready = true;
            bytes_in++;
            if (log_dsb) fprintf(stderr, "dsbz80: rx %02x (%.3f s)\n", rx_data, double(clock) / OUT_RATE);
            byte_timer = byte_samples;
        }
        // RxRDY drives the Z80's interrupt line (a level: IM 1, RST 38h)
        cycle_acc += cycles_per_out;
        while (cycle_acc > 0) {
            cpu.int_pending = rx_ready;
            if (rx_ready) cpu.int_data = 0xff;
            unsigned long before = cpu.cyc;
            z80_step(&cpu);
            cycle_acc -= double(cpu.cyc - before);
        }
        // the decoded stream, linearly resampled to 44.1 kHz
        resample_acc += double(frame_rate) / OUT_RATE;
        while (resample_acc >= 1) {
            resample_acc -= 1;
            cur[0] = nxt[0]; cur[1] = nxt[1];
            next_sample(nxt);
        }
        size_t o = (first + size_t(i)) * 2;
        if (o + 1 >= out.size()) continue;
        const double gain = vol / 128.0 * volume * MIX;
        for (int k = 0; k < 2; k++) {
            double v = (cur[k] + (nxt[k] - cur[k]) * resample_acc) * gain;
            out[o + k] = int16_t(std::clamp(int(out[o + k] + v), -32768, 32767));
        }
    }
}

} // namespace m3
