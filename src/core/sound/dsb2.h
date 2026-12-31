// The Digital Sound Board type 2 (DSB2): Daytona 2's music board. A 68000
// with its own program, listening to the main board's sound serial line
// (the same bytes the sound board gets), which starts and stops MPEG-1
// Layer II streams in 16 MB of ROM. Our code; the board as MAME 0.289's
// sega/dsb2.cpp describes it (BSD-3-Clause). TECHNICAL.md 6.
#pragma once
#include "../platform/rom_file.h"
#include "m68k_bus.h"
#include "mpeg_audio.h"
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace m3 {

class Dsb2 : public M68kBus {
public:
    static constexpr int CPU_HZ = 8000000;       // MAME's guess ("unknown clocks")
    static constexpr int OUT_RATE = 44100;       // mixed with the sound board
    static constexpr double MIX = 0.5;           // the stream's share against the sound board (TECHNICAL 6 "The mix")

    // false (and no error) when the set has no DSB2 files
    bool load(const std::string& dir);
    bool present() const { return !prog.empty(); }
    void unload() { prog.clear(); mpeg.reset(); }   // another set loaded: no such board
    void reset();
    // n samples at 44.1 kHz added (saturating) into out[2*first ...]
    void run(int n, std::vector<int16_t>& out, size_t first);
    void from_main(uint8_t b) { if (present()) serial.push_back(b); }
    // jukebox (tools, the menu): after a reset, music n as the game asks
    // for it (AE 10 n), sent once the program has started (at 1 s)
    void play_track(int n);
    // jukebox: music n now, without a reset when the program is running
    void next_track(int n) {
        if (clock < uint64_t(OUT_RATE)) { play_track(n); return; }
        for (uint8_t b : {uint8_t(0xae), uint8_t(0x10), uint8_t(n)}) timed.push_back({clock, b});
        asked_at = clock;
    }
    // jukebox: the music is over (asked for and finished, or none)
    bool track_over() const {
        return timed.empty() && serial.empty() && !playing && clock > asked_at + uint64_t(OUT_RATE) * 2;
    }

    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    int int_ack(int level) override;

    // counters for the tools
    uint64_t bytes_in = 0, plays = 0, stops = 0, frames_decoded = 0, loops = 0;
    uint32_t last_start = 0, last_end = 0;
    float volume = 1.0f;
    // a stream given to another board (a Scud course's own race tune, TECHNICAL 15):
    // a play from this start address is silent here; swap_level() is what
    // the player's volumes would have given it (0..1: the game's fades), 0 when none plays
    // swap_select: the same for the select screens' stream (Daytona's 0A),
    // which the front end's Scud selects tune carries over
    // swap_other: a second start address for swap_start's music (another singer's take of it)
    uint32_t swap_start = 0, swap_other = 0, swap_select = 0;
    bool swapped() const { return swapping && playing; }
    bool race_swapped() const { return swapped() && race_stream(last_start); }
    bool select_swapped() const { return swapped() && swap_select && last_start == swap_select; }
    float swap_level() const { return swapped() ? swap_gain : 0.0f; }
    // the swap addresses changed: the stream already playing is swapped (or not) now
    void swap_recheck() { swapping = playing && last_start && (race_stream(last_start) || last_start == swap_select); }

private:
    bool race_stream(uint32_t s) const { return s && (s == swap_start || s == swap_other); }
    bool swapping = false;
    float swap_gain = 0;
    plat::RomFile mpeg;   // mapped from dsb_mpeg.bin (read only)
    std::vector<uint8_t> prog, ram = std::vector<uint8_t>(0x20000);
    std::vector<uint8_t> cpu_context;
    std::unique_ptr<mpeg_audio> decoder;
    // i8251 receive side: a byte every 320 us (31250 baud, 10 bits)
    std::deque<uint8_t> serial;
    uint8_t rx_data = 0;
    bool rx_ready = false;
    double byte_timer = 0;
    // interrupts: 2 = the 1 kHz timer (held until acknowledged), 1 = a byte received
    bool timer_irq = false;
    double timer_acc = 0, cycle_acc = 0;
    uint64_t clock = 0;           // output samples since reset
    uint64_t asked_at = 0;        // jukebox: the last music asked for (output samples)
    std::deque<std::pair<uint64_t, uint8_t>> timed;   // jukebox: bytes due at a sample time
    void update_irq();
    // the MPEG player (MAME's fifo commands)
    enum Cmd { IDLE, START_HI, START_MD, START_LO, END_HI, END_MD, END_LO, VOLUME } cmd = IDLE;
    uint32_t start = 0, end = 0, mp_start = 0, mp_end = 0;
    uint32_t loop_start = 0, loop_end = 0;   // a start written while playing: where the stream goes on at its end
    bool playing = false;
    int player = 5;                          // the player of the last play (4 or 5)
    int start_player = 5;                    // the player of the last start address
    int vol_reg = 0;                         // VOLUME: which register the next byte sets
    uint8_t vol_b[8], vol_a[8];              // 0xB0-0xB7 (left), 0xA0-0xA7 (right): linear, 0xFE loudest
    bool frame_since_loop = false;
    int pos_bits = 0;
    short frame_buf[1152 * 2];
    int frame_samples = 0, frame_pos = 0, frame_rate = 32000, frame_channels = 2;
    double resample_acc = 0;      // position between two decoded samples
    int16_t cur[2] = {0, 0}, nxt[2] = {0, 0};
    void fifo_w(uint8_t v);
    bool next_sample(int16_t s[2]);
};

} // namespace m3
