// The Model 3 sound board: a 68000 (Musashi) with two SCSPs, each with
// 512 KB of its own RAM, the sound program and 8 to 16 MB of sample ROM. The
// main board talks to it over a MIDI-rate serial link into SCSP 1.
// Our code; the board as MAME 0.289's sega/model3.cpp maps it
// (BSD-3-Clause). TECHNICAL.md 6.
#pragma once
#include "../platform/rom_file.h"
#include "scsp.h"
#include "m68k_bus.h"
#include <cstdint>
#include <deque>
#include <utility>
#include <string>
#include <vector>

namespace m3 {

class SoundBoard : public M68kBus {
public:
    static constexpr int SAMPLE_RATE = 44100;
    static constexpr int CYCLES_PER_SAMPLE = 256;  // 68000 at 11.2896 MHz

    bool load(const std::string& dir, std::string& err);
    void reset();
    // run n samples; stereo int16 appended to out
    void run(int n, std::vector<int16_t>& out);
    // jukebox (the front end's music, no main board): reset, let the sound
    // program start, send the game's sound reset and "play music track";
    // replies to the main board are dropped (Reel603 TECHNICAL.md 11a)
    void play_track(int track);
    void stop_track() { play_track(-1); }
    // alone, for one game's effects (Scud's specials beside Daytona's board):
    // reset, the sound reset (FF) at 0.5 s and the game's own set-up bytes at
    // 1 s; commands sent after that with from_main (TECHNICAL 15 "Scud's
    // sound board alone"). ready(): the set-up has gone
    void start_alone(const std::vector<uint8_t>& setup);
    bool ready() const { return standalone && timed.empty(); }
    bool alone() const { return standalone; }
    void stop_alone() { standalone = false; }
    // a byte to the board alone: now if its set-up has gone, else right after it
    void send(uint8_t b) { if (timed.empty()) to_scsp.push_back(b); else timed.push_back({timed.back().first, b}); }
    // where the player's engine lies in the sample ROM (first, end; the
    // game's: BoardHooks::engine_samples; before reset()), and the engine's,
    // the other sounds' and the voices' (below) shares of the mix, 0..1 (the voices' may be more). No places: all "other"
    std::vector<std::pair<uint32_t, uint32_t>> engine_places;
    void set_mix(float engine, float other, float voice);
    // voices the game makes louder than the other sounds (the same way: BoardHooks::voice_samples), and by how much
    std::vector<std::pair<uint32_t, uint32_t>> voice_places;
    float voice_gain = 1.0f;
    // the serial link
    void from_main(uint8_t b) { to_scsp.push_back(b); }
    bool reply_ready() const { return !to_main.empty(); }
    uint8_t reply() { uint8_t b = to_main.empty() ? 0 : to_main.front(); if (!to_main.empty()) to_main.pop_front(); return b; }

    // the 68000's bus (called from the Musashi glue)
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    // its Musashi context (the core is shared with the DSB2)
    std::vector<uint8_t> cpu_context;

    uint64_t samples_run = 0;
    uint64_t bytes_in = 0, bytes_out = 0;

private:
    std::vector<uint8_t> ram1 = std::vector<uint8_t>(0x80000), ram2 = std::vector<uint8_t>(0x80000);
    std::vector<uint8_t> prog;
    plat::RomFile samples;   // mapped from snd_samples.bin (read only)
    Scsp scsp1, scsp2;
    // the sample ROM address each 512 bytes of the two RAMs were last filled
    // from: the 68000 copies its streams there, and a slot plays the copy
    std::vector<uint32_t> from1, from2;
    std::vector<uint8_t> kind1, kind2;   // 1: from one of engine_places, 2: of voice_places
    uint32_t last_sample = ~0u;   // the last sample ROM address read (~0: none since the last tag)
    std::deque<uint8_t> to_scsp, to_main;
    int byte_timer = 0;
    bool standalone = false;
    uint64_t clock = 0;                                  // samples since start
    std::deque<std::pair<uint64_t, uint8_t>> timed;      // jukebox: bytes sent at a sample time
    int irq_level = 0;
    uint16_t ctrl = 0;
    uint32_t bank = 0;   // the samples' half in the window at 0x800000 (set_ctrl)
    void set_ctrl(uint16_t v);
    void tag(std::vector<uint32_t>& from, std::vector<uint8_t>& kind, uint32_t a) {
        if (last_sample == ~0u) return;
        from[a >> Scsp::SRC_SHIFT] = last_sample;
        uint8_t e = 0;
        for (const auto& p : voice_places) if (last_sample >= p.first && last_sample < p.second) e = 2;
        for (const auto& p : engine_places) if (last_sample >= p.first && last_sample < p.second) e = 1;
        kind[a >> Scsp::SRC_SHIFT] = e;
        last_sample = ~0u;
    }
};

} // namespace m3
