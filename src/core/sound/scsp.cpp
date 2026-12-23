// SCSP (see scsp.h). Fixed point: play addresses and gains use 12
// fractional bits; envelope levels 10 bits of attenuation with 16 more of
// fraction.
#include "scsp.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace m3 {

namespace {
constexpr int SH = 12;     // gain / address fraction bits
constexpr int EGSH = 16;   // envelope fraction bits

// slot register fields (r = the slot's 16 registers)
inline int keyonex(const uint16_t* r) { return r[0] & 0x1000; }
inline int keyonb(const uint16_t* r) { return r[0] & 0x0800; }
inline int sbctl(const uint16_t* r) { return (r[0] >> 9) & 3; }
inline int ssctl(const uint16_t* r) { return (r[0] >> 7) & 3; }
inline int lpctl(const uint16_t* r) { return (r[0] >> 5) & 3; }
inline int pcm8b(const uint16_t* r) { return r[0] & 0x10; }
inline uint32_t sa(const uint16_t* r) { return (uint32_t(r[0] & 0xf) << 16) | r[1]; }
inline uint32_t lsa(const uint16_t* r) { return r[2]; }
inline uint32_t lea(const uint16_t* r) { return r[3]; }
inline int d2r(const uint16_t* r) { return (r[4] >> 11) & 0x1f; }
inline int d1r(const uint16_t* r) { return (r[4] >> 6) & 0x1f; }
inline int eghold(const uint16_t* r) { return r[4] & 0x20; }
inline int ar(const uint16_t* r) { return r[4] & 0x1f; }
inline int lpslnk(const uint16_t* r) { return r[5] & 0x4000; }
inline int krs(const uint16_t* r) { return (r[5] >> 10) & 0xf; }
inline int dl(const uint16_t* r) { return (r[5] >> 5) & 0x1f; }
inline int rr(const uint16_t* r) { return r[5] & 0x1f; }
inline int stwinh(const uint16_t* r) { return r[6] & 0x200; }
inline int sdir(const uint16_t* r) { return r[6] & 0x100; }
inline int tl(const uint16_t* r) { return r[6] & 0xff; }
inline int mdl(const uint16_t* r) { return (r[7] >> 12) & 0xf; }
inline int mdxsl(const uint16_t* r) { return (r[7] >> 6) & 0x3f; }
inline int mdysl(const uint16_t* r) { return r[7] & 0x3f; }
inline int oct(const uint16_t* r) { return (r[8] >> 11) & 0xf; }
inline int fns(const uint16_t* r) { return r[8] & 0x3ff; }
inline int lfof(const uint16_t* r) { return (r[9] >> 10) & 0x1f; }
inline int plfows(const uint16_t* r) { return (r[9] >> 8) & 3; }
inline int plfos(const uint16_t* r) { return (r[9] >> 5) & 7; }
inline int alfows(const uint16_t* r) { return (r[9] >> 3) & 3; }
inline int alfos(const uint16_t* r) { return r[9] & 7; }
inline int isel(const uint16_t* r) { return (r[10] >> 3) & 0xf; }
inline int imxl(const uint16_t* r) { return r[10] & 7; }
inline int disdl(const uint16_t* r) { return (r[11] >> 13) & 7; }
inline int dipan(const uint16_t* r) { return (r[11] >> 8) & 0x1f; }
inline int efsdl(const uint16_t* r) { return (r[11] >> 5) & 7; }
inline int efpan(const uint16_t* r) { return r[11] & 0x1f; }

// envelope times in ms by rate 0-63 (the chip's documented values)
const double attack_ms[64] = {
    1e5, 1e5, 8100, 6900, 6000, 4800, 4000, 3400, 3000, 2400, 2000, 1700, 1500, 1200, 1000, 860,
    760, 600, 500, 430, 380, 300, 250, 220, 190, 150, 130, 110, 95, 76, 63, 55,
    47, 38, 31, 27, 24, 19, 15, 13, 12, 9.4, 7.9, 6.8, 6.0, 4.7, 3.8, 3.4,
    3.0, 2.4, 2.0, 1.8, 1.6, 1.3, 1.1, 0.93, 0.85, 0.65, 0.53, 0.44, 0.40, 0.35, 0, 0};
const double decay_ms[64] = {
    1e5, 1e5, 118200, 101300, 88600, 70900, 59100, 50700, 44300, 35500, 29600, 25300, 22200, 17700, 14800, 12700,
    11100, 8900, 7400, 6300, 5500, 4400, 3700, 3200, 2800, 2200, 1800, 1600, 1400, 1100, 920, 790,
    690, 550, 460, 390, 340, 270, 230, 200, 170, 140, 110, 98, 85, 68, 57, 49,
    43, 34, 28, 25, 22, 18, 14, 12, 11, 8.5, 7.1, 6.1, 5.4, 4.3, 3.6, 3.1};
const float lfo_hz[32] = {0.17f, 0.19f, 0.23f, 0.27f, 0.34f, 0.39f, 0.45f, 0.55f, 0.68f, 0.78f, 0.92f, 1.10f, 1.39f, 1.60f, 1.87f, 2.27f,
                          2.87f, 3.31f, 3.92f, 4.79f, 6.15f, 7.18f, 8.60f, 10.8f, 14.4f, 17.2f, 21.5f, 28.7f, 43.1f, 57.4f, 86.1f, 172.3f};
const float alfo_db[8] = {0, 0.4f, 0.8f, 1.5f, 3.0f, 6.0f, 12.0f, 24.0f};
const float plfo_cents[8] = {0, 7.0f, 13.5f, 27.0f, 55.0f, 112.0f, 230.0f, 494.0f};
const float send_db[8] = {-1e6f, -36, -30, -24, -18, -12, -6, 0};

inline int32_t sext(int32_t v, int bits) { return int32_t(uint32_t(v) << (32 - bits)) >> (32 - bits); }

// the DSP's 16-bit float format for its delay memory
uint16_t dsp_pack(int32_t v) {
    int sign = (v >> 23) & 1;
    uint32_t t = uint32_t(v ^ (v << 1)) & 0xffffff;
    int e = 0;
    while (e < 12 && !(t & 0x800000)) { t <<= 1; e++; }
    if (e < 12) v = (v << e) & 0x3fffff; else v <<= 11;
    v >>= 11;
    v &= 0x7ff;
    return uint16_t(v | (sign << 15) | (e << 11));
}
int32_t dsp_unpack(uint16_t v) {
    int sign = (v >> 15) & 1, e = (v >> 11) & 15;
    int32_t m = int32_t(v & 0x7ff) << 11;
    if (e > 11) { e = 11; m |= sign << 22; } else m |= (sign ^ 1) << 22;
    m |= sign << 23;
    m = sext(m, 24);
    return m >> e;
}
}

void Scsp::build_tables() {
    for (int i = 0; i < 0x400; i++)
        eg_table[i] = int32_t(std::pow(10.0, (3.0 * (i - 0x3ff) / 32.0) / 20.0) * (1 << SH));
    for (int i = 0; i < 0x10000; i++) {
        int itl = i & 0xff, ipan = (i >> 8) & 0x1f, isdl = (i >> 13) & 7;
        float db = 0;
        static const float tl_db[8] = {0.4f, 0.8f, 1.5f, 3.0f, 6.0f, 12.0f, 24.0f, 48.0f};
        for (int b = 0; b < 8; b++) if (itl & (1 << b)) db -= tl_db[b];
        float tlv = std::pow(10.0f, db / 20.0f);
        float pdb = 0;
        if (ipan & 1) pdb -= 3;
        if (ipan & 2) pdb -= 6;
        if (ipan & 4) pdb -= 12;
        if (ipan & 8) pdb -= 24;
        float pan = (ipan & 0xf) == 0xf ? 0.0f : std::pow(10.0f, pdb / 20.0f);
        float lp = ipan < 0x10 ? pan : 1.0f, rp = ipan < 0x10 ? 1.0f : pan;
        float sdl = isdl ? std::pow(10.0f, send_db[isdl] / 20.0f) : 0.0f;
        lpan[i] = int(float(1 << SH) * 4.0f * lp * tlv * sdl);
        rpan[i] = int(float(1 << SH) * 4.0f * rp * tlv * sdl);
    }
    ar_table[0] = ar_table[1] = dr_table[0] = dr_table[1] = 0;
    for (int i = 2; i < 64; i++) {
        ar_table[i] = attack_ms[i] != 0 ? int((1023 * 1000.0) / (44100.0 * attack_ms[i]) * (1 << EGSH)) : (1024 << EGSH);
        dr_table[i] = int((1023 * 1000.0) / (44100.0 * decay_ms[i]) * (1 << EGSH));
    }
    // LFO waveforms: saw, square, triangle, noise (amplitude 0..255, pitch -128..127)
    uint32_t n = 0x1234567;
    for (int i = 0; i < 256; i++) {
        alfo_tables[0][i] = 255 - i;
        plfo_tables[0][i] = i < 128 ? i : i - 256;
        alfo_tables[1][i] = i < 128 ? 255 : 0;
        plfo_tables[1][i] = i < 128 ? 127 : -128;
        alfo_tables[2][i] = i < 128 ? 255 - i * 2 : i * 2 - 256;
        plfo_tables[2][i] = i < 64 ? i * 2 : i < 128 ? 255 - i * 2 : i < 192 ? 256 - i * 2 : i * 2 - 511;
        n = n * 1103515245u + 12345u;
        int a = int((n >> 16) & 0xff);
        alfo_tables[3][i] = a;
        plfo_tables[3][i] = 128 - a;
    }
    for (int s = 0; s < 8; s++) {
        for (int i = -128; i < 128; i++)
            pscales[s][i + 128] = int(256.0f * std::pow(2.0f, (plfo_cents[s] * float(i) / 128.0f) / 1200.0f));
        for (int i = 0; i < 256; i++)
            ascales[s][i] = int(256.0f * std::pow(10.0f, (-alfo_db[s] * float(i) / 256.0f) / 20.0f));
    }
    tables_ready = true;
}

void Scsp::reset() {
    if (!tables_ready) build_tables();
    for (auto& s : slots) { s = Slot{}; memset(s.r, 0, sizeof s.r); }
    memset(common, 0, sizeof common);
    memset(ringbuf, 0, sizeof ringbuf);
    dsp = Dsp{};
    memset(dsp.coef, 0, sizeof dsp.coef); memset(dsp.madrs, 0, sizeof dsp.madrs); memset(dsp.mpro, 0, sizeof dsp.mpro);
    memset(dsp.temp, 0, sizeof dsp.temp); memset(dsp.mems, 0, sizeof dsp.mems); memset(dsp.mixs, 0, sizeof dsp.mixs);
    memset(dsp.efreg, 0, sizeof dsp.efreg); memset(dsp.exts, 0, sizeof dsp.exts);
    midi_w = midi_r = 0;
    for (int i = 0; i < 3; i++) { timer_count[i] = 0xffff; timer_left[i] = -1; }
    bufptr = 0; mslc = 0; mslc_data = 0; irq_level = 0;
}

uint8_t Scsp::sci_level(int bit) const {
    // SCILV0-2 (0x24/0x26/0x28) give the three bits of each interrupt's level
    return uint8_t(((common[0x24 / 2] >> bit) & 1) | (((common[0x26 / 2] >> bit) & 1) << 1) | (((common[0x28 / 2] >> bit) & 1) << 2));
}

void Scsp::check_irq() {
    uint16_t& pend = common[0x20 / 2];
    uint16_t en = common[0x1e / 2];
    if (midi_w != midi_r) pend |= 8;
    int level = 0;
    if ((pend & 0x40) && (en & 0x40)) level = sci_level(6);
    else if ((pend & 0x80) && (en & 0x80)) level = sci_level(7);
    else if ((pend & 0x100) && (en & 0x100)) level = sci_level(7);
    else if ((pend & 8) && (en & 8)) level = sci_level(3);
    if (level != irq_level) { irq_level = level; if (irq) irq(level); }
    else if (level && irq) irq(level);
}

void Scsp::timer_set(int t) {
    uint16_t v = common[(0x18 + 2 * t) / 2];
    int prescale = 1 << ((v >> 8) & 7);
    timer_count[t] = (v & 0xff) << 8;
    // fires after (255 - count) * prescale samples
    timer_left[t] = (v & 0xff) != 255 ? (255 - (v & 0xff)) * prescale : -1;
}

uint32_t Scsp::pitch_step(const Slot& s) const {
    int octave = (oct(s.r) ^ 8) - 8 + SH - 10;
    uint32_t fn = uint32_t(fns(s.r)) + (1u << 10);
    return octave >= 0 ? fn << octave : fn >> -octave;
}

void Scsp::compute_eg(Slot& s) {
    int octave = (oct(s.r) ^ 8) - 8;
    int rate = krs(s.r) != 0xf ? octave + 2 * krs(s.r) + ((fns(s.r) >> 9) & 1) : 0;
    auto get = [&](const int* table, int r) { return table[std::clamp(rate + (r << 1), 0, 63)]; };
    s.eg_volume = 0x17f << EGSH;
    s.eg_ar = get(ar_table, ar(s.r));
    s.eg_d1r = get(dr_table, d1r(s.r));
    s.eg_d2r = get(dr_table, d2r(s.r));
    s.eg_rr = get(dr_table, rr(s.r));
    s.eg_dl = 0x1f - dl(s.r);
    s.eg_hold = eghold(s.r);
}

void Scsp::compute_lfo(Slot& s) {
    uint32_t step = uint32_t(256.0f * (lfo_hz[lfof(s.r)] * 256.0f / 44100.0f));
    if (plfos(s.r)) { s.plfo.step = step; s.plfo.table = plfo_tables[plfows(s.r)]; s.plfo.scale = pscales[plfos(s.r)]; }
    if (alfos(s.r)) { s.alfo.step = step; s.alfo.table = alfo_tables[alfows(s.r)]; s.alfo.scale = ascales[alfos(s.r)]; }
}

int Scsp::lfo_step(Lfo& l, bool pitch) {
    l.phase = uint16_t(l.phase + l.step);
    int p = l.table[l.phase >> 8];
    p = pitch ? l.scale[p + 128] : l.scale[p];
    return p << (SH - 8);
}

// M3_VOICE_LOG=S: a line for every key-on, a long one's every S seconds (5)
static double voice_log() {
    static const double s = [] { const char* e = getenv("M3_VOICE_LOG"); if (!e) return 0.0; const double v = atof(e); return v > 0 ? v : 5.0; }();
    return s;
}

uint32_t Scsp::piece(const Slot& s) const {
    return ((sa(s.r) + (pcm8b(s.r) ? s.cur >> SH : s.cur >> (SH - 1))) & ram_mask) >> SRC_SHIFT;
}

void Scsp::voice_sample(int i, int32_t l, int32_t r) {
    VoiceLog& v = voices[i];
    const Slot& s = slots[i];
    if (!v.n) v.from = samples;
    v.n++;
    const uint32_t a = source ? source[piece(s)] : ~0u;
    if (a != ~0u) { v.lo = std::min(v.lo, a); v.hi = std::max(v.hi, a); }
    if (s.step < v.step_lo) { v.step_lo = s.step; v.changes++; }
    if (s.step > v.step_hi) { v.step_hi = s.step; v.changes++; }
    v.sum += double(l) * l + double(r) * r;
    if (double(v.n) >= 44100 * voice_log()) voice_end(i);
}

void Scsp::voice_end(int i) {
    VoiceLog& v = voices[i];
    if (v.n) fprintf(stderr, "voice %d.%02d %8.3f s %6.3f s rom %06x-%06x step %05x-%05x moves %d rms %.0f\n", source_id, i, double(v.from) / 44100,
                     double(v.n) / 44100, v.lo, v.hi, v.step_lo, v.step_hi, v.changes, std::sqrt(v.sum / double(v.n) / 2));
    v = VoiceLog();
}

void Scsp::start(Slot& s) {
    if (voice_log() > 0) voice_end(int(&s - slots));
    static const bool log = getenv("M3_SCSP_LOG") != nullptr;   // debug: each key-on
    if (log) {
        fprintf(stderr, "scsp %p %.3f s slot %2d:", (void*)this, double(samples) / 44100, int(&s - slots));
        for (int i = 0; i < 16; i++) fprintf(stderr, " %04x", s.r[i]);
        fprintf(stderr, "\n");
    }
    s.active = true;
    s.cur = 0;
    s.nxt = 1 << SH;
    s.step = pitch_step(s);
    compute_eg(s);
    s.eg_state = ATTACK;
    s.eg_volume = 0x17f << EGSH;
    s.backwards = false;
    compute_lfo(s);
}

void Scsp::stop(Slot& s, bool keyoff) {
    if (keyoff) s.eg_state = RELEASE;
    else s.active = false;
    s.r[0] &= ~0x800;
}

int Scsp::eg_update(Slot& s) {
    switch (s.eg_state) {
    case ATTACK:
        s.eg_volume += s.eg_ar;
        if (s.eg_volume >= (0x3ff << EGSH)) {
            if (!lpslnk(s.r)) s.eg_state = s.eg_d1r >= (1024 << EGSH) ? DECAY2 : DECAY1;
            s.eg_volume = 0x3ff << EGSH;
        }
        if (s.eg_hold) return 0x3ff << (SH - 10);
        break;
    case DECAY1:
        s.eg_volume = std::max(0, s.eg_volume - s.eg_d1r);
        if ((s.eg_volume >> (EGSH + 5)) <= s.eg_dl) s.eg_state = DECAY2;
        break;
    case DECAY2:
        if (d2r(s.r) == 0) return (s.eg_volume >> EGSH) << (SH - 10);
        s.eg_volume = std::max(0, s.eg_volume - s.eg_d2r);
        break;
    case RELEASE:
        s.eg_volume -= s.eg_rr;
        if (s.eg_volume <= 0) { s.eg_volume = 0; stop(s, false); }
        break;
    }
    return (s.eg_volume >> EGSH) << (SH - 10);
}

int32_t Scsp::slot_sample(Slot& s, int16_t* ring_dst) {
    const uint16_t* r = s.r;
    if (ssctl(r) == 3) return 0;
    int step = int(s.step);
    if (plfos(r)) step = (step * lfo_step(s.plfo, true)) >> SH;
    uint32_t a1, a2;
    if (pcm8b(r)) { a1 = s.cur >> SH; a2 = s.nxt >> SH; }
    else { a1 = (s.cur >> (SH - 1)) & ~1u; a2 = (s.nxt >> (SH - 1)) & ~1u; }
    if (mdl(r) || mdxsl(r) || mdysl(r)) { // FM: modulation from the ring buffer
        int32_t m = (ringbuf[(bufptr + mdxsl(r)) & 63] + ringbuf[(bufptr + mdysl(r)) & 63]) / 2;
        m <<= 10;
        m >>= 0x1a - mdl(r);
        if (!pcm8b(r)) m <<= 1;
        a1 += uint32_t(m); a2 += uint32_t(m);
    }
    int32_t smp = 0;
    int32_t frac = int32_t(s.cur & ((1u << SH) - 1));
    if (ssctl(r) == 0) {
        uint32_t base = sa(r);
        int32_t p1, p2;
        if (pcm8b(r)) {
            p1 = int8_t(ram[(base + a1) & ram_mask]) << 8;
            p2 = int8_t(ram[(base + a2) & ram_mask]) << 8;
        } else {
            p1 = int16_t(ram16(base + a1));
            p2 = int16_t(ram16(base + a2));
        }
        smp = (p1 * ((1 << SH) - frac) + p2 * frac) >> SH;
    } else if (ssctl(r) == 1) {
        noise = noise * 1664525u + 1013904223u;
        smp = int16_t(noise >> 16);
    }
    if (sbctl(r) & 1) smp ^= 0x7fff;
    if (sbctl(r) & 2) smp = int16_t(smp ^ 0x8000);

    if (s.backwards) s.cur -= uint32_t(step); else s.cur += uint32_t(step);
    s.nxt = s.cur + (1u << SH);
    uint32_t addr[2] = {s.cur >> SH, s.nxt >> SH};
    uint32_t* saddr[2] = {&s.cur, &s.nxt};
    if (addr[0] >= lsa(r) && !s.backwards && lpslnk(r) && s.eg_state == ATTACK) s.eg_state = DECAY1;
    for (int k = 0; k < 2; k++) {
        int32_t rem;
        switch (lpctl(r)) {
        case 0: // no loop
            if (addr[k] >= lsa(r) && addr[k] >= lea(r)) stop(s, false);
            break;
        case 1: // loop
            if (addr[k] >= lea(r)) { rem = int32_t(*saddr[k] - (lea(r) << SH)); *saddr[k] = (lsa(r) << SH) + uint32_t(rem); }
            break;
        case 2: // reverse loop
            if (addr[k] >= lsa(r) && !s.backwards) {
                rem = int32_t(*saddr[k] - (lsa(r) << SH)); *saddr[k] = (lea(r) << SH) - uint32_t(rem); s.backwards = true;
            } else if ((addr[k] < lsa(r) || (*saddr[k] & 0x80000000u)) && s.backwards) {
                rem = int32_t((lsa(r) << SH) - *saddr[k]); *saddr[k] = (lea(r) << SH) - uint32_t(rem);
            }
            break;
        case 3: // ping-pong
            if (addr[k] >= lea(r)) {
                rem = int32_t(*saddr[k] - (lea(r) << SH)); *saddr[k] = (lea(r) << SH) - uint32_t(rem); s.backwards = true;
            } else if ((addr[k] < lsa(r) || (*saddr[k] & 0x80000000u)) && s.backwards) {
                rem = int32_t((lsa(r) << SH) - *saddr[k]); *saddr[k] = (lsa(r) << SH) + uint32_t(rem); s.backwards = false;
            }
            break;
        }
    }
    if (!sdir(r)) {
        if (alfos(r)) smp = (smp * lfo_step(s.alfo, false)) >> SH;
        if (s.eg_state == ATTACK) smp = (smp * eg_update(s)) >> SH;
        else smp = (smp * eg_table[eg_update(s) >> (SH - 10)]) >> SH;
    }
    if (!stwinh(r)) {
        uint16_t enc = uint16_t((sdir(r) ? 0 : tl(r)) | (7 << 13));
        *ring_dst = int16_t((smp * lpan[enc]) >> (SH + 1));
    }
    return smp;
}

void Scsp::dsp_step() {
    Dsp& d = dsp;
    if (d.stopped) return;
    memset(d.efreg, 0, sizeof d.efreg);
    int32_t acc = 0, memval = 0, frc = 0, yreg = 0;
    uint32_t adrs = 0;
    for (int step = 0; step < d.last_step; step++) {
        const uint16_t* ip = d.mpro + step * 4;
        uint32_t tra = (ip[0] >> 8) & 0x7f, twt = (ip[0] >> 7) & 1, twa = ip[0] & 0x7f;
        uint32_t xsel = (ip[1] >> 15) & 1, ysel = (ip[1] >> 13) & 3, ira = (ip[1] >> 6) & 0x3f, iwt = (ip[1] >> 5) & 1, iwa = ip[1] & 0x1f;
        uint32_t table = (ip[2] >> 15) & 1, mwt = (ip[2] >> 14) & 1, mrd = (ip[2] >> 13) & 1, ewt = (ip[2] >> 12) & 1;
        uint32_t ewa = (ip[2] >> 8) & 0xf, adrl = (ip[2] >> 7) & 1, frcl = (ip[2] >> 6) & 1, shift = (ip[2] >> 4) & 3;
        uint32_t yrl = (ip[2] >> 3) & 1, negb = (ip[2] >> 2) & 1, zero = (ip[2] >> 1) & 1, bsel = ip[2] & 1;
        uint32_t nofl = (ip[3] >> 15) & 1, coef = (ip[3] >> 9) & 0x3f, masa = (ip[3] >> 2) & 0x1f, adreb = (ip[3] >> 1) & 1, nxadr = ip[3] & 1;

        int32_t in;
        if (ira <= 0x1f) in = d.mems[ira];
        else if (ira <= 0x2f) in = d.mixs[ira - 0x20] << 4;
        else if (ira <= 0x31) in = d.exts[ira - 0x30] << 8;
        else return;
        in = sext(in, 24);
        if (iwt) { d.mems[iwa] = memval; if (ira == iwa) in = memval; }
        int32_t b = 0;
        if (!zero) { b = bsel ? acc : sext(d.temp[(tra + d.dec) & 0x7f], 24); if (negb) b = -b; }
        int32_t x = xsel ? in : sext(d.temp[(tra + d.dec) & 0x7f], 24);
        int32_t y;
        switch (ysel) {
        case 0: y = frc; break;
        case 1: y = d.coef[coef] >> 3; break;
        case 2: y = (yreg >> 11) & 0x1fff; break;
        default: y = (yreg >> 4) & 0x0fff; break;
        }
        if (yrl) yreg = in;
        int32_t shifted;
        switch (shift) {
        case 0: shifted = std::clamp(acc, -0x800000, 0x7fffff); break;
        case 1: shifted = std::clamp(acc * 2, -0x800000, 0x7fffff); break;
        case 2: shifted = sext(acc * 2, 24); break;
        default: shifted = sext(acc, 24); break;
        }
        y = sext(y, 13);
        acc = int32_t(((int64_t(x) * y) >> 12) + b);
        if (twt) d.temp[(twa + d.dec) & 0x7f] = shifted;
        if (frcl) frc = shift == 3 ? (shifted & 0xfff) : ((shifted >> 11) & 0x1fff);
        if (mrd || mwt) {
            uint32_t a = d.madrs[masa];
            if (!table) a += d.dec;
            if (adreb) a += adrs & 0xfff;
            if (nxadr) a++;
            a = table ? (a & 0xffff) : (a & (d.rbl - 1));
            a += d.rbp << 12;
            a <<= 1;
            if (mrd && (step & 1)) memval = nofl ? int32_t(ram16(a)) << 8 : dsp_unpack(ram16(a));
            if (mwt && (step & 1)) {
                uint16_t w = nofl ? uint16_t(shifted >> 8) : dsp_pack(shifted);
                uint32_t ra = a & ram_mask & ~1u;
                ram[ra] = uint8_t(w >> 8); ram[ra + 1] = uint8_t(w);
            }
        }
        if (adrl) adrs = shift == 3 ? uint32_t((shifted >> 12) & 0xfff) : uint32_t(in >> 16);
        if (ewt) d.efreg[ewa] = int16_t(d.efreg[ewa] + (shifted >> 8));
    }
    d.dec--;
    memset(d.mixs, 0, sizeof d.mixs);
}

void Scsp::sample(int32_t& left, int32_t& right) {
    samples++;
    int32_t l = 0, rr_ = 0;
    const bool mixed = engine && (engine_gain != 4096 || other_gain != 4096);
    const bool vlog = voice_log() > 0;
    for (int i = 0; i < 32; i++) {
        int16_t* dst = ringbuf + bufptr;
        Slot& s = slots[i];
        if (s.active) {
            const bool eng = mixed && engine[piece(s)];   // (before the slot moves on)
            int32_t smp = slot_sample(s, dst);
            if (mixed) smp = (smp * (eng ? engine_gain : other_gain)) >> 12;
            uint16_t enc = uint16_t((sdir(s.r) ? 0 : tl(s.r)) | (imxl(s.r) << 13));
            dsp.mixs[isel(s.r)] += (smp * lpan[enc]) >> (SH - 2);
            enc = uint16_t((sdir(s.r) ? 0 : tl(s.r)) | (dipan(s.r) << 8) | (disdl(s.r) << 13));
            l += (smp * lpan[enc]) >> SH;
            rr_ += (smp * rpan[enc]) >> SH;
            if (vlog) voice_sample(i, (smp * lpan[enc]) >> SH, (smp * rpan[enc]) >> SH);
        }
        bufptr = (bufptr + 1) & 63;
    }
    dsp_step();
    for (int i = 0; i < 16; i++) {
        const uint16_t* r = slots[i].r;
        if (efsdl(r)) {
            uint16_t enc = uint16_t((efpan(r) << 8) | (efsdl(r) << 13));
            l += (dsp.efreg[i] * lpan[enc]) >> SH;
            rr_ += (dsp.efreg[i] * rpan[enc]) >> SH;
        }
    }
    // master volume (0x00 bits 0-3); in 18-bit DAC mode (bit 8, which both
    // games set) the whole 18 bits, 4x the 16-bit mode's level, as Supermodel
    // balances it against the music (MAME scales it to the 16-bit level; the
    // board mixes it down again: TECHNICAL 6 "The mix")
    int mvol = common[0] & 0xf;
    const int sh = (common[0] & 0x100) ? 0 : 2;
    left = ((l >> sh) * mvol) / 15;
    right = ((rr_ >> sh) * mvol) / 15;

    // the MSLC monitor latches once per sample
    Slot& m = slots[mslc];
    uint32_t sgc = uint32_t(m.eg_state) & 3;
    uint32_t ca = (m.cur >> (SH + 12)) & 0xf;
    uint32_t eg = (0x1f - (m.eg_volume >> (EGSH + 5))) & 0x1f;
    mslc_data = uint16_t((ca << 7) | (sgc << 5) | eg);

    // timers: count down in samples
    for (int t = 0; t < 3; t++) {
        if (timer_left[t] < 0) continue;
        if (--timer_left[t] == 0) {
            timer_left[t] = -1;
            timer_count[t] = 0xffff;
            common[0x20 / 2] |= uint16_t(0x40 << t);
            uint16_t& reg = common[(0x18 + 2 * t) / 2];
            reg = uint16_t((reg & 0xff00) | 0xff);
            check_irq();
        }
    }
}

void Scsp::midi_in(uint8_t b) {
    midi_fifo[midi_w] = b;
    midi_w = (midi_w + 1) & 31;
    check_irq();
}

void Scsp::slot_written(int sn, int reg) {
    Slot& s = slots[sn];
    switch (reg & 0x1f) {
    case 0: case 1:
        if (keyonex(s.r)) { // key on/off executes for every slot
            for (auto& o : slots) {
                if (keyonb(o.r) && o.eg_state == RELEASE) start(o);
                if (!keyonb(o.r)) stop(o, true);
            }
            s.r[0] &= ~0x1000;
        }
        break;
    case 0x10: case 0x11: s.step = pitch_step(s); break;
    case 0xa: case 0xb:
        s.eg_rr = dr_table[std::clamp(rr(s.r) << 1, 0, 63)];
        s.eg_dl = 0x1f - dl(s.r);
        break;
    case 0x12: case 0x13: compute_lfo(s); break;
    }
}

void Scsp::common_written(int reg) {
    static const bool log0 = getenv("M3_SCSP_LOG") != nullptr;
    if (log0 && (reg & 0x3e) == 0) fprintf(stderr, "scsp %p %.3f s reg0 %04x\n", (void*)this, double(samples) / 44100, common[0]);
    switch (reg & 0x3e) {
    case 0x02: dsp.rbl = (8 * 1024) << ((common[1] >> 7) & 3); dsp.rbp = common[1] & 0x3f; break;
    case 0x06: if (midi_out) midi_out(uint8_t(common[3])); break;
    case 0x08: mslc = uint8_t((common[4] >> 11) & 0x1f); break;
    case 0x16: if (common[0x16 / 2] & 0x1000) dma(); break;
    case 0x18: timer_set(0); break;
    case 0x1a: timer_set(1); break;
    case 0x1c: timer_set(2); break;
    case 0x1e: check_irq(); break;
    case 0x22: { // SCIRE: acknowledge
        uint16_t ack = common[0x22 / 2];
        common[0x20 / 2] &= ~ack;
        // a timer that has run out shows up again at once (as on hardware, MAME notes)
        for (int t = 0; t < 3; t++) if (timer_count[t] == 0xffff && timer_left[t] < 0 && (ack & (0x40 << t))) {}
        if (irq_level && irq) { irq_level = 0; irq(0); }
        check_irq();
        break;
    }
    case 0x24: case 0x26: case 0x28: check_irq(); break;
    }
}

void Scsp::common_read(int reg) {
    switch (reg & 0x3e) {
    case 0x04: {
        uint16_t v = uint16_t((common[2] & 0xff00) | midi_fifo[midi_r]);
        if (midi_r != midi_w) midi_r = (midi_r + 1) & 31;
        if (midi_r == midi_w) { common[0x20 / 2] &= ~8; check_irq(); }
        common[2] = v;
        break;
    }
    case 0x08: common[4] = mslc_data; break;
    }
}

uint16_t Scsp::read16(uint32_t addr) {
    addr &= 0xffe;
    if (addr < 0x400) return slots[addr / 0x20].r[(addr & 0x1f) / 2];
    if (addr < 0x430) { common_read(int(addr & 0x3f)); return common[(addr & 0x3f) / 2]; }
    if (addr < 0x600) return 0;
    if (addr < 0x700) return uint16_t(ringbuf[(addr - 0x600) / 2]);
    if (addr < 0x780) return uint16_t(dsp.coef[(addr - 0x700) / 2]);
    if (addr < 0x800) return dsp.madrs[((addr - 0x780) / 2) & 31];
    if (addr < 0xc00) return dsp.mpro[(addr - 0x800) / 2];
    if (addr < 0xe00) return uint16_t((addr & 2) ? dsp.temp[(addr >> 2) & 0x7f] : dsp.temp[(addr >> 2) & 0x7f] >> 16);
    if (addr < 0xe80) return uint16_t((addr & 2) ? dsp.mems[(addr >> 2) & 0x1f] : dsp.mems[(addr >> 2) & 0x1f] >> 16);
    if (addr < 0xec0) return uint16_t((addr & 2) ? dsp.mixs[(addr >> 2) & 0xf] : dsp.mixs[(addr >> 2) & 0xf] >> 16);
    if (addr < 0xee0) return uint16_t(dsp.efreg[(addr - 0xec0) / 2]);
    if (addr < 0xee4) return uint16_t(dsp.exts[(addr - 0xee0) / 2]);
    return 0;
}

void Scsp::write16(uint32_t addr, uint16_t v, uint16_t mask) {
    addr &= 0xffe;
    uint16_t old = read16(addr);
    if (addr >= 0x400 && addr < 0x430 && (addr & 0x3e) == 0x04) old = common[2]; // no MIDI pop on a partial write
    v = uint16_t((old & ~mask) | (v & mask));
    if (addr < 0x400) {
        int sn = int(addr / 0x20);
        slots[sn].r[(addr & 0x1f) / 2] = v;
        slot_written(sn, int(addr & 0x1f));
    } else if (addr < 0x430) {
        common[(addr & 0x3f) / 2] = v;
        common_written(int(addr & 0x3f));
    } else if (addr < 0x600) {
    } else if (addr < 0x700) ringbuf[(addr - 0x600) / 2] = int16_t(v);
    else if (addr < 0x780) dsp.coef[(addr - 0x700) / 2] = int16_t(v);
    else if (addr < 0x800) dsp.madrs[((addr - 0x780) / 2) & 31] = v;
    else if (addr < 0xc00) {
        dsp.mpro[(addr - 0x800) / 2] = v;
        if (addr == 0xbf0) { // the last word of the program: start the DSP
            dsp.stopped = false;
            int i = 127;
            for (; i >= 0; i--) { const uint16_t* p = dsp.mpro + i * 4; if (p[0] || p[1] || p[2] || p[3]) break; }
            dsp.last_step = i + 1;
        }
    }
}

void Scsp::dma() {
    // transfers between the chip's memory and its registers (rare)
    uint32_t mea = (uint32_t(common[0x12 / 2]) & 0xfffe) | ((uint32_t(common[0x14 / 2]) & 0xf000) << 4);
    uint32_t rga = common[0x14 / 2] & 0x0ffe;
    uint32_t len = common[0x16 / 2] & 0x0ffe;
    bool to_mem = common[0x16 / 2] & 0x2000, gate = common[0x16 / 2] & 0x4000;
    for (uint32_t i = 0; i < len; i += 2, mea += 2, rga += 2) {
        if (to_mem) {
            uint16_t w = gate ? 0 : read16(rga);
            uint32_t a = mea & ram_mask & ~1u;
            ram[a] = uint8_t(w >> 8); ram[a + 1] = uint8_t(w);
        } else write16(rga, gate ? 0 : ram16(mea));
    }
    common[0x16 / 2] &= ~0x1000;
}

} // namespace m3
