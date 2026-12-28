// The Model 3 sound board (see sound_board.h).
#include "sound_board.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

extern "C" {
#include "m68k.h"
}

namespace m3 {

M68kBus* g_m68k_bus = nullptr;
std::recursive_mutex& m68k_lock() { static std::recursive_mutex mu; return mu; }

namespace {
SoundBoard* g_board = nullptr; // the sound board (for the SCSP's interrupt line)

bool read_file(const std::string& path, std::vector<uint8_t>& out, size_t expect) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    size_t n = size_t(f.tellg());
    if (expect && n != expect) return false;
    f.seekg(0);
    out.resize(n);
    f.read(reinterpret_cast<char*>(out.data()), std::streamsize(n));
    return bool(f);
}
}

bool SoundBoard::load(const std::string& dir, std::string& err) {
    // the sample ROM is 8, 12 or 16 MB (Bass, Scud Plus, Daytona 2)
    if (!read_file(dir + "/snd_prog.bin", prog, 0x80000) || !samples.open(dir + "/snd_samples.bin")
        || samples.size() < 0x800000 || (samples.size() & 0xfffff)) {
        err = dir + "/snd_prog.bin or snd_samples.bin missing (run tools/romtool.py)";
        return false;
    }
    return true;
}

// Sample ROMs over 8 MB: bit 4 of the control word shows the upper 8 MB in the
// whole window 0x800000-0xFFFFFF. (MAME switches parts of it with bit 5, which
// the games keep set: the player's own engine then came from the wrong half.
// TECHNICAL 6 "The sample ROM's upper half")
void SoundBoard::set_ctrl(uint16_t v) {
    ctrl = v;
    bank = (samples.size() > 0x800000 && (v & 0x10)) ? 0x800000 : 0;
}

void SoundBoard::reset() {
    std::lock_guard<std::recursive_mutex> l(m68k_lock());
    g_board = this;
    set_ctrl(0);
    std::fill(ram1.begin(), ram1.end(), 0);
    std::fill(ram2.begin(), ram2.end(), 0);
    memcpy(ram1.data(), prog.data(), 16); // the vector table seen at address 0 (MAME does the same)
    scsp1.ram = ram1.data();
    scsp2.ram = ram2.data();
    from1.assign(ram1.size() >> Scsp::SRC_SHIFT, ~0u);
    from2.assign(ram2.size() >> Scsp::SRC_SHIFT, ~0u);
    kind1.assign(from1.size(), 0);
    kind2.assign(from2.size(), 0);
    scsp1.kind = kind1.data();
    scsp2.kind = kind2.data();
    last_sample = ~0u;
    scsp1.source = from1.data();
    scsp2.source = from2.data();
    scsp2.source_id = 2;
    scsp1.reset();
    scsp2.reset();
    scsp1.irq = [this](int level) { irq_level = level; m68k_set_irq(unsigned(level)); };
    scsp1.midi_out = [this](uint8_t b) { to_main.push_back(b); bytes_out++; };
    scsp2.irq = nullptr;
    scsp2.midi_out = nullptr;
    to_scsp.clear();
    to_main.clear();
    byte_timer = 0;
    standalone = false;
    timed.clear();
    irq_level = 0;
    g_m68k_bus = this;
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_pulse_reset();
    cpu_context.resize(m68k_context_size());
    m68k_get_context(cpu_context.data());
}

void SoundBoard::set_mix(float engine, float other, float voice) {
    for (Scsp* c : {&scsp1, &scsp2}) {
        c->gain[1] = int(std::lround(engine * 4096));
        c->gain[0] = int(std::lround(other * 4096));
        c->gain[2] = voice_places.empty() ? c->gain[0] : int(std::lround(voice * voice_gain * 4096));
    }
}

void SoundBoard::run(int n, std::vector<int16_t>& out) {
    std::lock_guard<std::recursive_mutex> l(m68k_lock());
    // our 68000 on the shared core
    if (g_m68k_bus != this) { g_m68k_bus = this; m68k_set_context(cpu_context.data()); }
    g_board = this;
    for (int i = 0; i < n; i++) {
        while (!timed.empty() && clock >= timed.front().first) { to_scsp.push_back(timed.front().second); timed.pop_front(); }
        clock++;
        // one byte of the serial link every 320 us (10 bits at 31250 baud, ~14 samples)
        if (!to_scsp.empty() && --byte_timer <= 0) {
            scsp1.midi_in(to_scsp.front());
            to_scsp.pop_front();
            bytes_in++;
            byte_timer = 14;
        }
        m68k_execute(CYCLES_PER_SAMPLE);
        int32_t l1, r1, l2, r2;
        scsp1.sample(l1, r1);
        scsp2.sample(l2, r2);
        // half: headroom for the music added on top (TECHNICAL 6 "The mix")
        out.push_back(int16_t(std::clamp((l1 + l2) / 2, -32768, 32767)));
        out.push_back(int16_t(std::clamp((r1 + r2) / 2, -32768, 32767)));
        samples_run++;
    }
    if (standalone) to_main.clear();
    m68k_get_context(cpu_context.data());
}

void SoundBoard::play_track(int track) {
    reset();
    standalone = true;
    // the bytes the game sends before each piece of music (logged with
    // M3_LOG_UART): a MIDI reset, controller 0x50 cleared on channels
    // 11-15, its own set-up messages, then A0 10 nn = music nn. The sound
    // program needs time after the reset byte (FF) before it takes the
    // music: found by trying, 0.5 s failed and 0.75 s worked. FF goes at
    // 0.5 s, the set-up at 1 s, the music at 1.75 s.
    static const uint8_t init[] = {0xa0, 0x00, 0x02, 0xbf, 0x50, 0x00, 0xbe, 0x50, 0x00, 0xbd, 0x50, 0x00,
                                   0xbc, 0x50, 0x00, 0xbb, 0x50, 0x00, 0xa8, 0x70, 0x00, 0xa0, 0x01, 0xe3,
                                   0xa0, 0x03, 0x80, 0xa8, 0x75, 0x50};
    const uint64_t t0 = clock;
    timed.push_back({t0 + SAMPLE_RATE / 2, 0xff});
    for (uint8_t b : init) timed.push_back({t0 + SAMPLE_RATE, b});
    if (track >= 0)
        for (uint8_t b : {uint8_t(0xa0), uint8_t(0x10), uint8_t(track)}) timed.push_back({t0 + SAMPLE_RATE * 7 / 4, b});
}
void SoundBoard::start_alone(const std::vector<uint8_t>& setup) {
    reset();
    standalone = true;
    const uint64_t t0 = clock;
    timed.push_back({t0 + SAMPLE_RATE / 2, 0xff});
    for (uint8_t b : setup) timed.push_back({t0 + SAMPLE_RATE, b});
}
// 68000 map: 0x000000 RAM 1 (SCSP 1's), 0x100000 SCSP 1, 0x200000 RAM 2,
// 0x300000 SCSP 2, 0x400000 control, 0x600000 program, 0x800000 8 MB of the
// samples: the lower half or the upper (set_ctrl).
uint8_t SoundBoard::read8(uint32_t a) {
    uint16_t w = read16(a & ~1u);
    return (a & 1) ? uint8_t(w) : uint8_t(w >> 8);
}

uint16_t SoundBoard::read16(uint32_t a) {
    a &= 0xffffff;
    auto be16 = [](const auto& v, uint32_t o) { return o + 1 < v.size() ? uint16_t(v[o] << 8 | v[o + 1]) : uint16_t(0); };
    if (a < 0x080000) return be16(ram1, a);
    if (a >= 0x100000 && a < 0x101000) return scsp1.read16(a & 0xfff);
    if (a >= 0x200000 && a < 0x280000) return be16(ram2, a - 0x200000);
    if (a >= 0x300000 && a < 0x301000) return scsp2.read16(a & 0xfff);
    if (a >= 0x600000 && a < 0x680000) return be16(prog, a - 0x600000);
    if (a >= 0x800000) { last_sample = a - 0x800000 + bank; return be16(samples, last_sample); }
    return 0;
}

void SoundBoard::write8(uint32_t a, uint8_t v) {
    a &= 0xffffff;
    if (a < 0x080000) { ram1[a] = v; tag(from1, kind1, a); return; }
    if (a >= 0x200000 && a < 0x280000) { ram2[a - 0x200000] = v; tag(from2, kind2, a - 0x200000); return; }
    uint16_t w = (a & 1) ? v : uint16_t(v << 8);
    uint16_t mask = (a & 1) ? 0x00ff : 0xff00;
    if (a >= 0x100000 && a < 0x101000) scsp1.write16(a & 0xffe, w, mask);
    else if (a >= 0x300000 && a < 0x301000) scsp2.write16(a & 0xffe, w, mask);
    else if (a >= 0x400000 && a < 0x400002) set_ctrl(w);
}

void SoundBoard::write16(uint32_t a, uint16_t v) {
    a &= 0xffffff;
    if (a < 0x080000) { ram1[a] = uint8_t(v >> 8); ram1[a + 1] = uint8_t(v); tag(from1, kind1, a); return; }
    if (a >= 0x200000 && a < 0x280000) { ram2[a - 0x200000] = uint8_t(v >> 8); ram2[a - 0x200000 + 1] = uint8_t(v); tag(from2, kind2, a - 0x200000); return; }
    if (a >= 0x100000 && a < 0x101000) scsp1.write16(a & 0xffe, v);
    else if (a >= 0x300000 && a < 0x301000) scsp2.write16(a & 0xffe, v);
    else if (a >= 0x400000 && a < 0x400002) set_ctrl(v);
}

} // namespace m3

// ---- Musashi's callbacks: to whichever board's 68000 is running
extern "C" {
unsigned int m68k_read_memory_8(unsigned int a) { return m3::g_m68k_bus->read8(a); }
unsigned int m68k_read_memory_16(unsigned int a) { return m3::g_m68k_bus->read16(a & ~1u); }
unsigned int m68k_read_memory_32(unsigned int a) { return (unsigned(m3::g_m68k_bus->read16(a & ~1u)) << 16) | m3::g_m68k_bus->read16((a + 2) & ~1u); }
void m68k_write_memory_8(unsigned int a, unsigned int v) { m3::g_m68k_bus->write8(a, uint8_t(v)); }
void m68k_write_memory_16(unsigned int a, unsigned int v) { m3::g_m68k_bus->write16(a & ~1u, uint16_t(v)); }
void m68k_write_memory_32(unsigned int a, unsigned int v) { m3::g_m68k_bus->write16(a & ~1u, uint16_t(v >> 16)); m3::g_m68k_bus->write16((a + 2) & ~1u, uint16_t(v)); }
unsigned int m68k_read_disassembler_8(unsigned int a) { return m3::g_m68k_bus->read8(a); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return m3::g_m68k_bus->read16(a & ~1u); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }
int m3_m68k_int_ack(int level) { return m3::g_m68k_bus->int_ack(level); }
}
