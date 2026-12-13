// The DSBZ80 music board: Scud Race's (and Model 1/2 games') Digital Sound
// Board. A Z80 with its own program listening to the main board's sound
// serial line, which starts, loops and stops MPEG-1 Layer II streams in 8 MB
// of ROM. Our code (MIT); the board as MAME 0.289's sega/dsbz80.cpp
// describes it (BSD-3-Clause, R. Belmont, Olivier Galibert). TECHNICAL.md 14.
#pragma once
#include "../platform/rom_file.h"
#include "mpeg_audio.h"
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "z80.h"
}

namespace m3 {

class DsbZ80 {
public:
    static constexpr int CPU_HZ = 4000000;       // MAME's guess
    static constexpr int OUT_RATE = 44100;       // mixed with the sound board
    static constexpr double MIX = 0.5;           // the stream's share against the sound board (TECHNICAL 6 "The mix")

    // false (and no error) when the set has no DSB files
    bool load(const std::string& dir);
    bool present() const { return !prog.empty(); }
    void unload() { prog.clear(); mpeg.reset(); }   // another set loaded: no such board
    void reset();
    // n samples at 44.1 kHz added (saturating) into out[2*first ...]
    void run(int n, std::vector<int16_t>& out, size_t first);
    void from_main(uint8_t b) { if (present()) serial.push_back(b); }
    // jukebox (tools, the menu): after a reset, music n as Scud's program
    // asks for it (AF 6F n), sent once the Z80's program has started (1.5 s)
    void play_track(int n);
    // jukebox: music n now, without a reset when the program is running
    void next_track(int n) {
        if (clock < uint64_t(OUT_RATE) * 3 / 2) { play_track(n); return; }
        for (uint8_t b : {uint8_t(0xaf), uint8_t(0x6f), uint8_t(n)}) timed.push_back({clock, b});
        asked_at = clock;
    }
    // jukebox: the music is over (asked for and finished, or none)
    bool track_over() const {
        return timed.empty() && serial.empty() && state == 0 && clock > asked_at + uint64_t(OUT_RATE) * 2;
    }

    // counters for the tools
    uint64_t bytes_in = 0, plays = 0, stops = 0, frames_decoded = 0, loops = 0;
    uint32_t last_start = 0, last_end = 0;
    float volume = 1.0f;

private:
    plat::RomFile mpeg;   // mapped from dsb_mpeg.bin (read only)
    std::vector<uint8_t> prog, ram = std::vector<uint8_t>(0x8000);
    z80 cpu{};
    std::unique_ptr<mpeg_audio> decoder;
    // i8251 receive side: a byte every 320 us (31250 baud, 10 bits)
    std::deque<uint8_t> serial;
    std::deque<std::pair<uint64_t, uint8_t>> timed;   // jukebox: bytes due at a sample time
    uint64_t asked_at = 0;        // jukebox: the last music asked for (output samples)
    uint8_t rx_data = 0;
    bool rx_ready = false;
    double byte_timer = 0, cycle_acc = 0;
    uint64_t clock = 0;           // output samples since reset
    // the MPEG player (MAME's ports 0xE0-0xE9)
    uint32_t start = 0, end = 0, mp_start = 0, mp_end = 0, lp_start = 0, lp_end = 0;
    int state = 0;                // 0 stopped, 1 play once, 2 play and loop
    int vol = 0x7f, pan = 0;
    int pos_bits = 0;
    short frame_buf[1152 * 2];
    int frame_samples = 0, frame_pos = 0, frame_rate = 32000, frame_channels = 2;
    double resample_acc = 0;
    int16_t cur[2] = {0, 0}, nxt[2] = {0, 0};
    bool next_sample(int16_t s[2]);
    static uint8_t mem_r(void* u, uint16_t a);
    static void mem_w(void* u, uint16_t a, uint8_t v);
    static uint8_t port_r(z80* z, uint8_t p);
    static void port_w(z80* z, uint8_t p, uint8_t v);
};

} // namespace m3
