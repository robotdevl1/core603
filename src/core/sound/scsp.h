// Yamaha YMF292 "SCSP": 32 PCM/FM slots, timers and interrupts, a MIDI
// port and an effects DSP. Our code; the chip's behaviour as MAME 0.289's
// scsp.cpp / scspdsp.cpp model it (BSD-3-Clause, ElSemi, R. Belmont,
// kingshriek). Reel603's TECHNICAL.md 11; ours 6.
#pragma once
#include <cstdint>
#include <functional>

namespace m3 {

class Scsp {
public:
    // the chip's own memory: big-endian bytes (the 68000's view), 512 KB
    uint8_t* ram = nullptr;
    uint32_t ram_mask = 0x7ffff;
    // where in the sample ROM each 512 bytes of the memory were last filled
    // from (SoundBoard's 68000 copies its streams; ~0 = nowhere yet)
    static constexpr int SRC_SHIFT = 9;
    const uint32_t* source = nullptr;
    // what a slot plays from each piece: 0 any sound, 1 the game's own-slider
    // sound (an engine, a siren), 2 a voice it makes louder; and each kind's
    // share of the mix (4096 = whole; SoundBoard::set_mix)
    const uint8_t* kind = nullptr;
    int gain[3] = {4096, 4096, 4096};
    int source_id = 1;   // which of the two chips (the log)
    // interrupt to the 68000: level (0-7) or 0 to clear
    std::function<void(int level)> irq;
    // bytes sent out of the MIDI port
    std::function<void(uint8_t)> midi_out;

    void reset();
    uint16_t read16(uint32_t addr);
    void write16(uint32_t addr, uint16_t v, uint16_t mask = 0xffff);
    void midi_in(uint8_t b);
    // one 44.1 kHz output sample (16-bit range, stereo)
    void sample(int32_t& left, int32_t& right);

private:
    enum EgState { ATTACK, DECAY1, DECAY2, RELEASE };
    struct Lfo { uint16_t phase = 0; uint32_t step = 0; const int* table = nullptr; const int* scale = nullptr; };
    struct Slot {
        uint16_t r[16];          // registers (0x20 bytes per slot)
        bool active = false, backwards = false;
        uint32_t cur = 0, nxt = 0, step = 0;    // play address 20.12 fixed point
        int eg_volume = 0, eg_ar = 0, eg_d1r = 0, eg_d2r = 0, eg_rr = 0, eg_dl = 0;
        EgState eg_state = RELEASE;
        bool eg_hold = false;
        Lfo plfo, alfo;
    };
    struct Dsp {
        uint32_t rbp = 0, rbl = 8 * 1024;
        int16_t coef[64];
        uint16_t madrs[32];
        uint16_t mpro[128 * 4];
        int32_t temp[128], mems[32], mixs[16];
        int16_t efreg[16], exts[2];
        uint32_t dec = 0;
        bool stopped = true;
        int last_step = 0;
    };

    // M3_VOICE_LOG: what one key-on played (its place in the ROM, pitch, level)
    struct VoiceLog { uint64_t from = 0, n = 0; uint32_t lo = ~0u, hi = 0; uint32_t step_lo = ~0u, step_hi = 0; int changes = 0; double sum = 0; };
    VoiceLog voices[32];
    void voice_sample(int i, int32_t l, int32_t r);
    void voice_end(int i);
    // the piece of memory (SRC_SHIFT) a slot plays from now
    uint32_t piece(const Slot& s) const;
    void slot_written(int s, int reg);
    void common_written(int reg);
    void common_read(int reg);
    void start(Slot& s);
    void stop(Slot& s, bool keyoff);
    void compute_eg(Slot& s);
    void compute_lfo(Slot& s);
    int eg_update(Slot& s);
    int32_t slot_sample(Slot& s, int16_t* ring_dst);
    uint32_t pitch_step(const Slot& s) const;
    int lfo_step(Lfo& l, bool pitch);
    void check_irq();
    uint8_t sci_level(int bit) const;
    void timer_set(int t);
    void dma();
    void dsp_step();
    uint16_t ram16(uint32_t a) const { a &= ram_mask & ~1u; return uint16_t(ram[a] << 8 | ram[a + 1]); }

    Slot slots[32];
    uint16_t common[0x18];        // 0x30 bytes of common registers
    int16_t ringbuf[128];
    uint8_t bufptr = 0;
    Dsp dsp;
    uint8_t midi_fifo[32]; uint8_t midi_w = 0, midi_r = 0;
    int timer_count[3] = {0xffff, 0xffff, 0xffff};
    int timer_left[3] = {-1, -1, -1};          // samples until the timer fires (-1 off)
    uint8_t mslc = 0;
    uint16_t mslc_data = 0;
    int irq_level = 0;
    uint64_t samples = 0;         // output samples since power on (debug log)
    // tables
    int32_t eg_table[0x400];
    int lpan[0x10000], rpan[0x10000];
    int ar_table[64], dr_table[64];
    int plfo_tables[4][256], alfo_tables[4][256];
    int pscales[8][256], ascales[8][256];
    bool tables_ready = false;
    void build_tables();
    uint32_t noise = 1;
};

} // namespace m3
