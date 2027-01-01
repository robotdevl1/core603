// core603's tests without any game (our code, MIT): what can be checked with
// no ROM and no game on the core, so CI can run it on every push (TECHNICAL 18
// "The tests"). A game's own tests are its own program (Cab603's: cab603_tests.cpp).
//   core603_tests                 every test (CTest runs this)
//   core603_tests fuzz [N] [SEED] the recompiler against the interpreter, N programs from SEED
//   core603_tests NAME            one test: ppc, fuzz, settings, arcade_look, fs, gpu_driver
// The game-level checks (races run with the player's ROMs) are
// tools/dev/regress.sh; this file covers the parts that are plain logic.
#include "test_main.h"
#include "core/video/tilegen.h"
#include "core/cpu/ppc.h"
#include "core/recomp/jit.h"
#include "core/platform/fs.h"
#include "core/platform/gpu_driver.h"
#include "core/sound/limiter.h"
#include "core/sound/sound_board.h"
#include "core/video/scene.h"
#include "miniz.h"
#include "core/ui/settings.h"
#include "core/video/vk_renderer.h"
#include "core/ui/logo.h"
#include "core/ui/game_font.h"
#include "core/ui/title_picture.h"
#include "core/tools/picture_pipe.h"
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>

// ---------------------------------------------------------------- the CPU

// RAM at 0 and nothing else: a device access is a test's mistake
struct TestBus : ppc::Bus {
    std::vector<uint8_t> ram = std::vector<uint8_t>(RAM);
    static constexpr uint32_t RAM = 0x80000;   // 512 KB: code at 0x1000, data at 0x20000..0x40000
    uint64_t io = 0;
    TestBus() { map(0, RAM, ram.data(), true); }
    uint8_t io_r8(uint32_t) override { io++; return 0; }
    uint16_t io_r16(uint32_t) override { io++; return 0; }
    uint32_t io_r32(uint32_t) override { io++; return 0; }
    uint64_t io_r64(uint32_t) override { io++; return 0; }
    void io_w8(uint32_t, uint8_t) override { io++; }
    void io_w16(uint32_t, uint16_t) override { io++; }
    void io_w32(uint32_t, uint32_t) override { io++; }
    void io_w64(uint32_t, uint64_t) override { io++; }
    void w32(uint32_t a, uint32_t v) { ram[a] = uint8_t(v >> 24); ram[a + 1] = uint8_t(v >> 16); ram[a + 2] = uint8_t(v >> 8); ram[a + 3] = uint8_t(v); }
};

// instruction words (the PowerPC architecture's forms)
static uint32_t D(uint32_t op, uint32_t rt, uint32_t ra, uint32_t imm) { return op << 26 | rt << 21 | ra << 16 | (imm & 0xffff); }
static uint32_t X(uint32_t rt, uint32_t ra, uint32_t rb, uint32_t xo, uint32_t rc = 0) { return 31u << 26 | rt << 21 | ra << 16 | rb << 11 | xo << 1 | rc; }
static uint32_t XO(uint32_t rt, uint32_t ra, uint32_t rb, uint32_t xo, uint32_t oe, uint32_t rc) { return 31u << 26 | rt << 21 | ra << 16 | rb << 11 | oe << 10 | xo << 1 | rc; }
static uint32_t RLW(uint32_t op, uint32_t rs, uint32_t ra, uint32_t sh, uint32_t mb, uint32_t me, uint32_t rc) { return op << 26 | rs << 21 | ra << 16 | sh << 11 | mb << 6 | me << 1 | rc; }
static uint32_t FA(uint32_t op, uint32_t t, uint32_t a, uint32_t b, uint32_t c, uint32_t xo, uint32_t rc) { return op << 26 | t << 21 | a << 16 | b << 11 | c << 6 | xo << 1 | rc; }
static uint32_t FX(uint32_t t, uint32_t a, uint32_t b, uint32_t xo, uint32_t rc) { return 63u << 26 | t << 21 | a << 16 | b << 11 | xo << 1 | rc; }
static uint32_t SPR(uint32_t rt, uint32_t spr, uint32_t xo) { return 31u << 26 | rt << 21 | (spr & 31) << 16 | (spr >> 5) << 11 | xo << 1; }

// one instruction by the interpreter
static void step(ppc::Cpu& c, TestBus& b, uint32_t op) {
    c.s.pc = 0x1000;
    b.w32(0x1000, op);
    c.step_one();
}

// known answers, from the architecture (the fuzz below only says the two agree)
static void test_ppc() {
    TestBus b;
    auto c = std::make_unique<ppc::Cpu>();
    c->bus = &b;
    c->reset();
    c->s.msr = ppc::MSR_FP;
    auto& s = c->s;
    s.r[4] = 0xffffffff; s.r[5] = 1;
    step(*c, b, XO(3, 4, 5, 10, 0, 0));          // addc
    CHECK_EQ(s.r[3], 0u); CHECK_EQ(s.xer_ca, 1u);
    s.r[4] = 1; s.r[5] = 0;
    step(*c, b, XO(3, 4, 5, 8, 0, 0));           // subfc r3 = r5 - r4
    CHECK_EQ(s.r[3], 0xffffffffu); CHECK_EQ(s.xer_ca, 0u);
    s.r[4] = 5; s.r[5] = 3; s.xer_ca = 1;
    step(*c, b, XO(3, 4, 5, 138, 0, 0));         // adde
    CHECK_EQ(s.r[3], 9u); CHECK_EQ(s.xer_ca, 0u);
    s.r[4] = 0x7fffffff; s.r[5] = 1; s.xer_so = 0;
    step(*c, b, XO(3, 4, 5, 266, 1, 1));         // addo.
    CHECK_EQ(s.r[3], 0x80000000u); CHECK_EQ(s.xer_ov, 1u); CHECK_EQ(s.xer_so, 1u);
    CHECK_EQ(s.cr >> 28, 0x9u);                  // LT and SO
    s.r[4] = 0x80000001;
    step(*c, b, X(4, 3, 1, 824));                // srawi r3, r4, 1
    CHECK_EQ(s.r[3], 0xc0000000u); CHECK_EQ(s.xer_ca, 1u);
    s.r[4] = 0x12345678;
    step(*c, b, RLW(21, 4, 3, 8, 24, 31, 0));    // rlwinm r3, r4, 8, 24, 31
    CHECK_EQ(s.r[3], 0x12u);
    s.r[3] = 0xffffffff;
    step(*c, b, RLW(20, 4, 3, 16, 0, 15, 0));    // rlwimi r3, r4, 16, 0, 15
    CHECK_EQ(s.r[3], 0x5678ffffu);
    s.r[4] = 0x00010000;
    step(*c, b, X(4, 3, 0, 26));                 // cntlzw
    CHECK_EQ(s.r[3], 15u);
    s.r[4] = 0xfffffff9; s.r[5] = 2;
    step(*c, b, XO(3, 4, 5, 491, 0, 0));         // divw: -7 / 2 = -3
    CHECK_EQ(s.r[3], 0xfffffffdu);
    s.r[4] = 0x80000000; s.r[5] = 0x80000000;
    step(*c, b, XO(3, 4, 5, 11, 0, 0));          // mulhwu
    CHECK_EQ(s.r[3], 0x40000000u);
    s.r[4] = 0xffffffff;
    step(*c, b, D(11, 0 << 2, 4, 0));            // cmpwi cr0, r4, 0
    CHECK_EQ(s.cr >> 28, 0x8u | s.xer_so);
    step(*c, b, D(10, 1 << 2, 4, 0));            // cmplwi cr1, r4, 0
    CHECK_EQ((s.cr >> 24) & 0xe, 0x4u);          // GT
    s.r[31] = 0x20000; b.w32(0x20010, 0x11223344);
    step(*c, b, D(32, 3, 31, 0x10));             // lwz
    CHECK_EQ(s.r[3], 0x11223344u);
    s.r[28] = 0x10;
    step(*c, b, X(3, 31, 28, 534));              // lwbrx
    CHECK_EQ(s.r[3], 0x44332211u);
    step(*c, b, D(42, 3, 31, 0x12));             // lha 0x3344
    CHECK_EQ(s.r[3], 0x3344u);
    b.w32(0x20014, 0x80000000);
    step(*c, b, D(42, 3, 31, 0x14));             // lha 0x8000: sign extended
    CHECK_EQ(s.r[3], 0xffff8000u);
    s.f[1] = 1.5; s.f[2] = 2.25;
    step(*c, b, FA(63, 3, 1, 2, 0, 21, 0));      // fadd
    CHECK(s.f[3] == 3.75);
    s.f[1] = 1.0; s.f[2] = 3.0;
    step(*c, b, FA(59, 3, 1, 2, 0, 18, 0));      // fdivs: rounded to single
    CHECK(s.f[3] == double(1.0f / 3.0f));
    s.f[1] = 2.0; s.f[2] = 3.0; s.f[4] = 0.5;
    step(*c, b, FA(63, 3, 1, 2, 4, 29, 0));      // fmadd 2 * 0.5 + 3
    CHECK(s.f[3] == 4.0);
    s.f[2] = -2.7;
    step(*c, b, FX(3, 0, 2, 15, 0));             // fctiwz
    uint64_t bits; memcpy(&bits, &s.f[3], 8);
    CHECK_EQ(uint32_t(bits), 0xfffffffeu);
    s.f[1] = -1.0; s.f[2] = 5.0; s.f[4] = 7.0;
    step(*c, b, FA(63, 3, 1, 4, 2, 23, 0));      // fsel: f1 < 0, so f4
    CHECK(s.f[3] == 7.0);
    s.f[1] = 1.0; s.f[2] = 2.0;
    step(*c, b, FX(2 << 2, 1, 2, 0, 0));         // fcmpu cr2, f1, f2
    CHECK_EQ((s.cr >> 20) & 0xf, 0x8u);
    CHECK_EQ(c->unknown_count, 0u);
    CHECK_EQ(b.io, 0ull);
}

// The fuzz: random programs of the integer, load / store, branch and float
// instructions the games use, run by the interpreter alone and by the
// recompiler (blocks hot after 2 runs, compiled before each slice goes on);
// the state, the clock and the RAM must end the same (TECHNICAL 8: the
// recompiler is exact). A loop of CTR turns round a body of random words.
struct Program { std::vector<uint32_t> body; ppc::State init; std::vector<uint8_t> data; };

static constexpr uint32_t CODE = 0x1000, LEAF = 0x3000, DATA = 0x20000, DATA_LEN = 0x20000;

static Program make_program(uint32_t seed) {
    std::mt19937 g(seed);
    auto rnd = [&](uint32_t n) { return uint32_t(g() % n); };
    auto reg = [&] { return 3 + rnd(25); };   // r3..r27 (r28 index, r29 moving base, r30 spare, r31 base)
    auto fr = [&] { return rnd(32); };
    Program p{};
    ppc::State& s = p.init;
    for (int i = 0; i < 32; i++) {
        const uint32_t pick[] = {0, 1, 0xffffffffu, 0x80000000u, 0x7fffffffu, uint32_t(g()), uint32_t(g()) & 0xff, uint32_t(g()) & 0xffff};
        s.r[i] = pick[rnd(8)];
        const double fpick[] = {0.0, -0.0, 1.0, -1.5, 3.25e10, 1e-310, INFINITY, -INFINITY, NAN, double(int32_t(g())) / 977.0,
                                double(float(int32_t(g())) / 13.0f), 2147483648.0, -2147483649.0, 0.5};
        s.f[i] = fpick[rnd(14)];
    }
    s.r[28] = 0x100; s.r[29] = DATA + 0x10000; s.r[31] = DATA;
    s.cr = g(); s.lr = g(); s.xer_ca = rnd(2); s.xer_ov = rnd(2); s.xer_so = rnd(2);
    s.msr = ppc::MSR_FP; s.pvr = 0x00060103;
    s.fpscr = rnd(4);   // the rounding mode
    p.data.resize(DATA_LEN);
    for (auto& d : p.data) d = uint8_t(g());
    // a few floats a load can find (the rest random bits)
    for (int i = 0; i < 64; i++) {
        uint32_t at = rnd(DATA_LEN / 8) * 8;
        double v = s.f[rnd(32)];
        uint64_t bits; memcpy(&bits, &v, 8);
        for (int k = 0; k < 8; k++) p.data[at + k] = uint8_t(bits >> (56 - 8 * k));
    }

    const int n = 8 + int(rnd(40));
    auto& b = p.body;
    auto off4 = [&] { return rnd(0x3ff0 / 4) * 4; };
    while (int(b.size()) < n) {
        const uint32_t rt = reg(), ra = reg(), rb = reg(), rc = rnd(4) == 0, oe = rnd(5) == 0;
        switch (rnd(26)) {
        case 0: { const uint32_t xo[] = {266, 10, 138, 202, 234, 40, 8, 136, 200, 232, 104};
                  b.push_back(XO(rt, ra, rb, xo[rnd(11)], oe, rc)); break; }
        case 1: { const uint32_t xo[] = {235, 75, 11, 491, 459};
                  uint32_t x = xo[rnd(5)]; b.push_back(XO(rt, ra, rb, x, (x == 75 || x == 11) ? 0 : oe, rc)); break; }
        case 2: { const uint32_t xo[] = {28, 60, 444, 412, 316, 476, 124, 284, 24, 536, 792};
                  b.push_back(X(rt, ra, rb, xo[rnd(11)], rc)); break; }
        case 3: { const uint32_t xo[] = {26, 954, 922};
                  b.push_back(X(rt, ra, 0, xo[rnd(3)], rc)); break; }
        case 4: b.push_back(X(rt, ra, rnd(32), 824, rc)); break;   // srawi
        case 5: { const uint32_t op[] = {14, 15, 12, 13, 8, 7, 28, 29, 24, 25, 26, 27};
                  uint32_t o = op[rnd(12)]; uint32_t imm = rnd(3) ? g() : rnd(2) ? 0 : 0xffff;
                  b.push_back(D(o, rt, (o == 14 || o == 15) && rnd(4) == 0 ? 0 : ra, imm)); break; }
        case 6: b.push_back(RLW(20 + rnd(2), rt, ra, rnd(32), rnd(32), rnd(32), rc)); break;   // rlwimi / rlwinm
        case 7: b.push_back(RLW(23, rt, ra, rb, rnd(32), rnd(32), rc)); break;                 // rlwnm
        case 8: b.push_back(rnd(2) ? X(rnd(8) << 2, ra, rb, rnd(2) ? 0 : 32) : D(10 + rnd(2), rnd(8) << 2, ra, g())); break;   // cmp
        case 9: { const uint32_t xo[] = {257, 449, 193, 225, 33, 289, 129, 417};
                  b.push_back(19u << 26 | rnd(32) << 21 | rnd(32) << 16 | rnd(32) << 11 | xo[rnd(8)] << 1); break; }
        case 10: switch (rnd(5)) {
                 case 0: b.push_back(X(rt, 0, 0, 19)); break;                                  // mfcr
                 case 1: b.push_back(31u << 26 | rt << 21 | rnd(256) << 12 | 144 << 1); break;  // mtcrf
                 case 2: b.push_back(19u << 26 | rnd(8) << 23 | rnd(8) << 18); break;           // mcrf
                 case 3: b.push_back(31u << 26 | rnd(8) << 23 | 512 << 1); break;               // mcrxr
                 default: b.push_back(SPR(rt, rnd(2) ? 1 : 8, rnd(2) ? 339 : 467)); break;      // mfxer mtxer mflr mtlr
                 } break;
        case 11: case 12: { const uint32_t op[] = {32, 34, 40, 42, 36, 38, 44};   // lwz lbz lhz lha stw stb sth
                  uint32_t o = op[rnd(7)]; uint32_t at = o == 34 || o == 38 ? rnd(0x3ff0) : o == 40 || o == 42 || o == 44 ? rnd(0x1ff8) * 2 : off4();
                  b.push_back(D(o, rt, 31, at)); break; }
        case 13: { const uint32_t xo[] = {23, 151, 534, 662, 790, 918, 87, 215};   // indexed, byte-reversed
                  b.push_back(X(rt, 31, 28, xo[rnd(8)])); break; }
        case 14: b.push_back(D(rnd(2) ? 33 : 37, rt, 29, (rnd(33) - 16) * 4)); break;   // lwzu / stwu on r29
        case 15: b.push_back(D(47, 20 + rnd(12), 31, off4())); break;                    // stmw
        case 16: { const uint32_t op[] = {48, 50, 52, 54};   // lfs lfd stfs stfd
                  b.push_back(D(op[rnd(4)], fr(), 31, rnd(0x7fe) * 8)); break; }
        case 17: case 18: { const uint32_t xo[] = {18, 20, 21, 25, 28, 29, 30, 31, 23};
                  uint32_t x = xo[rnd(9)], op = x == 23 || rnd(2) ? 63 : 59;
                  b.push_back(FA(op, fr(), fr(), x == 25 ? 0 : fr(), x >= 23 || x == 25 ? fr() : 0, x, rc)); break; }
        case 19: { const uint32_t xo[] = {12, 14, 15, 40, 72, 264, 136};
                  b.push_back(FX(fr(), 0, fr(), xo[rnd(7)], rc)); break; }
        case 20: b.push_back(rnd(2) ? FA(59, fr(), 0, fr(), 0, 24, rc) : FA(63, fr(), 0, fr(), 0, 26, rc)); break;   // fres frsqrte
        case 21: b.push_back(FX(rnd(8) << 2, fr(), fr(), rnd(2) ? 0 : 32, 0)); break;   // fcmpu fcmpo
        case 22: b.push_back(rnd(2) ? FX(fr(), 0, 0, 583, rc) : (63u << 26 | 7u << 23 | rnd(4) << 12 | 134 << 1)); break;   // mffs, mtfsfi RN
        case 23: { uint32_t skip = 1 + rnd(3);   // a forward bc over 1..3 words
                  b.push_back(16u << 26 | (rnd(2) ? 12u : 4u) << 21 | rnd(32) << 16 | (skip + 1) * 4);
                  break; }
        case 24: { uint32_t at = CODE + 4 * uint32_t(b.size());   // bl to the leaf
                  b.push_back(18u << 26 | ((LEAF - at) & 0x03fffffc) | 1); break; }
        default: b.push_back(D(14, rt, ra, g())); break;
        }
    }
    // a bc's target past the body lands on the bdnz (the words are only ever added)
    for (size_t i = 0; i < b.size(); i++)
        if ((b[i] >> 26) == 16) {
            uint32_t bd = b[i] & 0xfffc;
            if (i + bd / 4 > b.size()) b[i] = (b[i] & ~0xfffcu) | uint32_t((b.size() - i) * 4);
        }
    return p;
}

struct Run { ppc::State s; uint64_t cycles; uint32_t frac; std::vector<uint8_t> ram; uint32_t unknown; uint64_t native_insns; };

static Run run_program(const Program& p, bool jit) {
    TestBus b;
    auto c = std::make_unique<ppc::Cpu>();
    c->bus = &b;
    c->reset();
    c->s = p.init;
    c->s.ctr = 24;
    c->s.pc = CODE;
    memcpy(&b.ram[DATA], p.data.data(), DATA_LEN);
    uint32_t a = CODE;
    for (uint32_t w : p.body) { b.w32(a, w); a += 4; }
    b.w32(a, 16u << 26 | 16u << 21 | ((CODE - a) & 0xfffc));   // bdnz CODE
    b.w32(a + 4, 0x48000000);                                   // b .
    b.w32(LEAF, D(14, 3, 3, 1));                                // addi r3, r3, 1
    b.w32(LEAF + 4, 0x4e800020);                                // blr
    for (uint32_t v = 0x100; v < 0x1000; v += 0x100) b.w32(v, 0x48000000);   // an exception stops in place
    std::unique_ptr<rec::Jit> j;
    if (jit) { j = std::make_unique<rec::Jit>(*c, b.ram.data(), TestBus::RAM); c->native_hot = 2; }
    for (uint64_t t = 64; t <= 6000; t += 64) {
        c->run(t);
        if (j) j->wait_idle();
    }
    j.reset();   // its workers done before the RAM moves
    return Run{c->s, c->cycles, c->tb_frac, std::move(b.ram), c->unknown_count, c->native_insns};
}

static std::string state_diff(const ppc::State& x, const ppc::State& y) {
    std::ostringstream o;
    auto u = [&](const char* name, int i, uint64_t a, uint64_t b) {
        if (a == b) return;
        o << " " << name; if (i >= 0) o << i;
        char t[64]; snprintf(t, sizeof t, " %llx/%llx", (unsigned long long)a, (unsigned long long)b); o << t;
    };
    for (int i = 0; i < 32; i++) u("r", i, x.r[i], y.r[i]);
    for (int i = 0; i < 32; i++) { uint64_t a, b; memcpy(&a, &x.f[i], 8); memcpy(&b, &y.f[i], 8); u("f", i, a, b); }
    u("pc", -1, x.pc, y.pc); u("lr", -1, x.lr, y.lr); u("ctr", -1, x.ctr, y.ctr); u("cr", -1, x.cr, y.cr);
    u("fpscr", -1, x.fpscr, y.fpscr); u("so", -1, x.xer_so, y.xer_so); u("ov", -1, x.xer_ov, y.xer_ov);
    u("ca", -1, x.xer_ca, y.xer_ca); u("bc", -1, x.xer_bc, y.xer_bc); u("msr", -1, x.msr, y.msr);
    u("tb", -1, x.tb, y.tb); u("dec", -1, x.dec, y.dec);
    std::string r = o.str();
    return r.empty() ? " (another field)" : r;
}

static void test_fuzz(int count = 300, uint32_t first = 1) {
    uint64_t translated = 0;
    int shown = 0;
    for (int k = 0; k < count; k++) {
        const uint32_t seed = first + uint32_t(k);
        Program p = make_program(seed);
        Run a = run_program(p, false), b = run_program(p, true);
        translated += b.native_insns;
        if (a.unknown) { failures++; fprintf(stderr, "  FAIL fuzz seed %u: the interpreter does not know a word made\n", seed); }
        bool same = memcmp(&a.s, &b.s, sizeof a.s) == 0 && a.cycles == b.cycles && a.frac == b.frac && a.ram == b.ram;
        if (same) continue;
        failures++;
        if (shown++ >= 3) continue;
        fprintf(stderr, "  FAIL fuzz seed %u (again: core603_tests fuzz 1 %u): interpreter/recompiler:%s", seed, seed,
                state_diff(a.s, b.s).c_str());
        if (a.cycles != b.cycles) fprintf(stderr, " cycles %llu/%llu", (unsigned long long)a.cycles, (unsigned long long)b.cycles);
        for (size_t i = 0; i < a.ram.size(); i++)
            if (a.ram[i] != b.ram[i]) { fprintf(stderr, " ram %zx %02x/%02x", i, a.ram[i], b.ram[i]); break; }
        fprintf(stderr, "\n   words:");
        for (uint32_t w : p.body) fprintf(stderr, " %08x", w);
        fprintf(stderr, "\n");
    }
    // the recompiler must have run a fair share, or the test checks nothing
    CHECK(translated > uint64_t(count) * 100);
    printf("  fuzz: %d programs, %llu instructions run translated\n", count, (unsigned long long)translated);
}

// ---------------------------------------------------------------- the CRT look

static void test_crt() {
    CHECK_EQ(m3::crt_lines(1080), 384); CHECK_EQ(m3::crt_lines(960), 384); CHECK_EQ(m3::crt_lines(720), 240);
    CHECK_EQ(m3::crt_lines(1080, 480), 360); CHECK_EQ(m3::crt_lines(2160, 480), 480);
    m3::RenderSettings s;
    s.height = 2160; s.crt = 1;
    CHECK_EQ(m3::crt_look(s, 2160).lines, 384); CHECK(!m3::crt_look(s, 2160).rows);
    s.crt = 3;
    CHECK_EQ(m3::crt_look(s, 2160).lines, 240);
    CHECK(m3::crt_look(s, 2160).curve_y == 0);
    s.crt_curve = 2;   // a Trinitron's sides stay upright
    CHECK(m3::crt_look(s, 2160).curve_x == 0); CHECK(m3::crt_look(s, 2160).curve_y > 0);
    s.height = 384;    // a low picture: a line a row, whatever the tube
    CHECK_EQ(m3::crt_look(s, 2160).lines, 384); CHECK(m3::crt_look(s, 2160).rows);
    s.crt_count = 240;
    CHECK_EQ(m3::crt_look(s, 2160).lines, 240); CHECK(!m3::crt_look(s, 2160).rows);
    // no look and no thickness takes a beam below black (crt.frag: 1 - a + b)
    for (s.crt = 1; s.crt < m3::CRT_STYLES; s.crt++)
        for (s.crt_gaps = 0; s.crt_gaps < 3; s.crt_gaps++) {
            const float g = m3::crt_look(s, 2160).gap_dark;
            CHECK(1.0f - g + std::max(g - 0.75f, 0.0f) * 0.571f > -0.001f);
        }
}

// ---------------------------------------------------------------- the volume above 100

static void test_limiter() {
    const size_t late = size_t(m3::Limiter::LOOK) * 2;
    auto tone = [&](double amp) {
        std::vector<int16_t> v;
        for (int i = 0; i < 44100; i++) {
            const double x = amp * std::sin(i * 2 * 3.14159265358979 * 440 / 44100);
            v.push_back(int16_t(std::lround(x))); v.push_back(int16_t(std::lround(-x / 2)));
        }
        return v;
    };
    // at 1: the same samples, LOOK frames later, full scale and all, whatever the pieces
    std::vector<int16_t> in = tone(32767), out;
    in[2000] = -32768;
    m3::Limiter a;
    for (size_t i = 0; i < in.size(); i += 1532) {
        std::vector<int16_t> part(in.begin() + long(i), in.begin() + long(std::min(i + 1532, in.size())));
        a.run(part, 1.0f);
        out.insert(out.end(), part.begin(), part.end());
    }
    CHECK_EQ(out.size(), in.size());
    int differ = 0;
    for (size_t i = 0; i + late < in.size(); i++) differ += out[i + late] != in[i];
    CHECK_EQ(differ, 0);
    // quiet: exactly twice as loud
    in = out = tone(8000);
    m3::Limiter b;
    b.run(out, 2.0f);
    differ = 0;
    for (size_t i = 0; i + late < in.size(); i++) differ += out[i + late] != in[i] * 2;
    CHECK_EQ(differ, 0);
    // a loud burst out of quiet: not cut flat, the sides' balance kept
    in = tone(3000);
    for (size_t i = 20000; i < 40000; i++) in[i] = int16_t(in[i] * 10);
    out = in;
    m3::Limiter c;
    c.run(out, 2.0f);
    int top = 0, flat = 0, off = 0;
    for (size_t i = 0; i + 1 < out.size(); i += 2) {
        top = std::max(top, std::abs(int(out[i])));
        flat += i >= 2 && std::abs(int(out[i])) >= 32766 && out[i] == out[i - 2];
        off += std::abs(int(out[i]) + 2 * int(out[i + 1])) > 32;   // (the burst: 20 times the rounding)
    }
    CHECK(top <= 32767); CHECK(top > 30000); CHECK(flat < 40); CHECK_EQ(off, 0);
    // well after the burst: twice as loud again
    int after = 0;
    for (size_t i = out.size() - 400; i < out.size(); i++) after = std::max(after, std::abs(int(out[i])));
    CHECK(after > 5900);
}

// ---------------------------------------------------------------- settings

// the core's lines of settings.ini: written, read back, a hand-edited file
static void test_settings() {
    const std::string path = (temp_dir() / "settings.ini").string();
    ui::Settings a;
    a.fullscreen = false; a.widescreen = false; a.show_fps = true; a.lighting = 0; a.texture_filter = 2;
    a.msaa = 8; a.render_height = 720; a.scale_3d = 150; a.ao = 3; a.motion_blur = 2; a.hdr = true; a.hdr_white = 300; a.crt = 4; a.crt_lines = 240; a.crt_gaps = 2; a.crt_curve = 1; a.smooth = false; a.bloom = true;
    a.volume = 33; a.music_volume = 44; a.sfx_volume = 55; a.engine_volume = 65; a.voice_volume = 75;
    a.max_aspect = 2; a.menu_colour = 1; a.dead_zone = 7; a.wheel_range = 60;
    a.force_strength = 25; a.game_set = "someset";
    a.bind[ui::STEER_LEFT].key = "Right Shift"; a.bind[ui::ACCEL].pad = "righttrigger"; a.bind[ui::BRAKE].key = "";
    CHECK(a.save(path));
    ui::Settings b;
    CHECK(b.load(path));
    CHECK(!b.fullscreen); CHECK(!b.widescreen); CHECK(b.show_fps);
    CHECK_EQ(b.lighting, 0); CHECK_EQ(b.texture_filter, 2); CHECK_EQ(b.msaa, 8); CHECK_EQ(b.render_height, 720); CHECK_EQ(b.scale_3d, 150); CHECK_EQ(b.ao, 3); CHECK_EQ(b.motion_blur, 2); CHECK(b.hdr); CHECK_EQ(b.hdr_white, 300); CHECK_EQ(b.crt, 4); CHECK_EQ(b.crt_lines, 240); CHECK_EQ(b.crt_gaps, 2); CHECK_EQ(b.crt_curve, 1);
    CHECK(!b.smooth); CHECK(b.bloom);
    {   // Reset to defaults: the page's rows as a new player's, the rest kept
        ui::Settings c = b, n;
        n.first_engine_volume(); n.first_voice_volume();
        c.reset(true, true, true);
        CHECK(c.fullscreen); CHECK(c.quality_is(2)); CHECK_EQ(c.motion_blur, 0); CHECK_EQ(c.crt, 0); CHECK_EQ(c.scale_3d, 100); CHECK_EQ(c.menu_colour, 2);
        CHECK_EQ(c.volume, n.volume); CHECK_EQ(c.sfx_volume, 100); CHECK_EQ(c.engine_volume, 50); CHECK_EQ(c.voice_volume, 50);
        CHECK_EQ(c.dead_zone, 7); CHECK_EQ(c.wheel_range, 60); CHECK_EQ(c.force_strength, 25); CHECK(c.game_set == "someset"); CHECK(c.bind[ui::STEER_LEFT].key == "Right Shift");
    }
    // Quality: the defaults are Medium, bloom off; each level is itself alone, and one row changed is none
    { ui::Settings c; CHECK(!c.bloom); CHECK(c.quality_is(2)); }
    {   // a game that asks for bloom: on, still Medium; each level itself alone; a saved "off" kept
        ui::Settings c; c.bloom_by_default(); CHECK(c.bloom); CHECK(c.quality_is(2));
        for (int l = 0; l < ui::Settings::QUALITY_COUNT; l++) {
            c.set_quality(l); CHECK_EQ(int(c.bloom), int(l >= 2));
            for (int m = 0; m < ui::Settings::QUALITY_COUNT; m++) CHECK_EQ(int(c.quality_is(m)), int(l == m));
        }
        c.set_quality(2); c.bloom = false; CHECK(c.save(path));
        ui::Settings r; r.bloom_by_default(); CHECK(r.load(path)); CHECK(!r.bloom);
    }
    for (int l = 0; l < ui::Settings::QUALITY_COUNT; l++) {
        ui::Settings c; c.set_quality(l);
        CHECK(c.save(path)); ui::Settings r; CHECK(r.load(path));
        for (int m = 0; m < ui::Settings::QUALITY_COUNT; m++) CHECK_EQ(int(r.quality_is(m)), int(l == m));
        r.motion_blur = 1; CHECK(r.quality_is(l)); r.set_quality(l); CHECK_EQ(r.motion_blur, 1);   // the player's alone
        r.scale_3d = 150; CHECK(r.quality_is(l)); r.set_quality(l); CHECK_EQ(r.scale_3d, 150);   // the player's alone
        r.bloom = !r.bloom;
        for (int m = 0; m < ui::Settings::QUALITY_COUNT; m++) CHECK(!r.quality_is(m));
    }
    CHECK_EQ(b.volume, 33); CHECK_EQ(b.music_volume, 44); CHECK_EQ(b.sfx_volume, 55); CHECK_EQ(b.engine_volume, 65); CHECK_EQ(b.voice_volume, 75);
    b.first_engine_volume(); CHECK_EQ(b.engine_volume, 65);   // chosen: kept
    a.volume = 150; CHECK(a.save(path)); { ui::Settings c; c.load(path); CHECK_EQ(c.volume, 150); }
    { ui::Settings c; c.first_engine_volume(); CHECK_EQ(c.sfx_volume, 100); CHECK_EQ(c.engine_volume, 50); }
    b.first_voice_volume(); CHECK_EQ(b.voice_volume, 75);
    { ui::Settings c; CHECK_EQ(c.voice_volume, -1); c.first_engine_volume(); c.first_voice_volume(); CHECK_EQ(c.voice_volume, 50); }   // the middle
    { ui::Settings c; c.first_engine_volume(false); CHECK_EQ(c.sfx_volume, 80); CHECK_EQ(c.engine_volume, 80); }
    { ui::Settings c; c.sfx_volume = 60; c.first_engine_volume(); CHECK_EQ(c.sfx_volume, 60); CHECK_EQ(c.engine_volume, 30); }
    CHECK_EQ(b.max_aspect, 2); CHECK_EQ(b.menu_colour, 1);
    CHECK_EQ(b.dead_zone, 7); CHECK_EQ(b.wheel_range, 60); CHECK_EQ(b.force_strength, 25);
    CHECK(b.game_set == "someset");
    CHECK(b.bind[ui::STEER_LEFT].key == "Right Shift"); CHECK(b.bind[ui::ACCEL].pad == "righttrigger");
    CHECK(b.bind[ui::BRAKE].key.empty());
    // a hand-edited file: comments, unknown keys, values out of range, Windows line ends
    {
        std::ofstream f(path, std::ios::binary);
        f << "# a comment\r\nno_such_key = 3\r\nmsaa = 3\r\nlighting = 7\r\nrender_height = 600\r\nscale_3d = 70\r\nambient_occlusion = 9\r\nmotion_blur = 7\r\n\r\ngarbage line\r\nvolume = 12  \r\n";
    }
    ui::Settings c;
    CHECK(c.load(path));
    CHECK_EQ(c.msaa, 2); CHECK_EQ(c.lighting, 1); CHECK_EQ(c.render_height, 720); CHECK_EQ(c.scale_3d, 67); CHECK_EQ(c.ao, 3); CHECK_EQ(c.motion_blur, 2); CHECK_EQ(c.volume, 12);
    ui::Settings d;
    CHECK(!d.load((temp_dir() / "none.ini").string()));
}

// ---------------------------------------------------------------- files

// Android's custom GPU drivers (core/platform/gpu_driver.*): a driver zip unpacked,
// listed, put in again over itself and removed; zips that are no driver refused
static void test_gpu_driver() {
    namespace gd = plat::gpu_driver;
    const std::string root = (temp_dir() / "drivers").string();
    auto zip_of = [](std::vector<std::pair<std::string, std::string>> files) {
        mz_zip_archive z{};
        mz_zip_writer_init_heap(&z, 0, 0);
        for (auto& [n, d] : files) mz_zip_writer_add_mem(&z, n.c_str(), d.data(), d.size(), MZ_DEFAULT_COMPRESSION);
        void* buf = nullptr; size_t len = 0;
        mz_zip_writer_finalize_heap_archive(&z, &buf, &len);
        std::string out(static_cast<char*>(buf), len);
        mz_zip_writer_end(&z);
        return out;
    };
    // the usual zip: meta.json (in a folder here) naming the library
    std::string z = zip_of({{"turnip/meta.json", "{\"schemaVersion\": 1, \"name\": \"Turnip \\\"test\\\"\", \"driverVersion\": \"Vulkan 1.3.289\",\n \"libraryName\": \"vulkan.ad07XX.so\", \"minApi\": 27}"},
                            {"turnip/vulkan.ad07XX.so", "ELF"}, {"readme.txt", "not ours"}});
    gd::Driver d;
    std::string err;
    CHECK(gd::install(z.data(), z.size(), root, d, err));
    CHECK(d.name == "Turnip \"test\""); CHECK(d.version == "Vulkan 1.3.289"); CHECK(d.library == "vulkan.ad07XX.so");
    CHECK(d.dir == "Turnip_test_Vulkan_1.3.289");
    { gd::Driver t; t.name = "Mesa Turnip driver v26.0.0 - R8"; CHECK(t.short_name() == "Turnip v26.0.0 R8");
      t.name = "Qualcomm driver v840 for Adreno 7xx"; CHECK(t.short_name() == "Qualcomm v840 for\xe2\x80\xa6"); }
    CHECK(fs::is_regular_file(fs::path(root) / d.dir / "vulkan.ad07XX.so"));
    CHECK(!fs::exists(fs::path(root) / d.dir / "readme.txt"));   // outside the driver's folder
    CHECK(gd::install(z.data(), z.size(), root, d, err));         // again: replaced, still one
    // a lone .so: its name, our meta.json written
    std::string z2 = zip_of({{"libvulkan_freedreno.so", "ELF"}});
    gd::Driver d2;
    CHECK(gd::install(z2.data(), z2.size(), root, d2, err));
    CHECK(d2.name == "libvulkan_freedreno"); CHECK(d2.version.empty());
    auto all = gd::list(root);
    CHECK_EQ(int(all.size()), 2);
    gd::Driver f;
    CHECK(gd::find(root, d.dir, f) && f.label() == d.label());
    CHECK(!gd::find(root, "../drivers", f)); CHECK(!gd::find(root, "", f));
    // not drivers
    std::string bad1 = zip_of({{"a.so", "x"}, {"b.so", "y"}}), bad2 = zip_of({{"meta.json", "{\"name\": \"x\", \"libraryName\": \"gone.so\"}"}}),
                bad3 = zip_of({{"meta.json", "{\"name\": \"x\", \"libraryName\": \"../../evil.so\"}"}, {"x.so", "z"}});
    CHECK(!gd::install(bad1.data(), bad1.size(), root, f, err));
    CHECK(!gd::install(bad2.data(), bad2.size(), root, f, err));
    CHECK(!gd::install(bad3.data(), bad3.size(), root, f, err));
    CHECK(!gd::install("nope", 4, root, f, err));
    CHECK_EQ(int(gd::list(root).size()), 2);   // no half-made folder listed
    CHECK(gd::remove(root, d.dir));
    CHECK_EQ(int(gd::list(root).size()), 1);
    // the GPUs offered a driver of their own
    CHECK(gd::supported(gd::VENDOR_QUALCOMM) && gd::supported(gd::VENDOR_ARM) && !gd::supported(0x1002));
#ifndef _WIN32
    // a library that is no driver, and none at all: refused with a reason
    err.clear();
    CHECK(!gd::open_library((fs::path(root) / "none.so").string(), err) && !err.empty());
    err.clear();
    CHECK(!gd::open_library("libm.so.6", err) && !err.empty());
#endif
}

static void test_fs() {
    const fs::path dir = temp_dir() / "fs";
    CHECK(plat::make_dir(dir.string()));
    CHECK(!plat::make_dir(dir.string()));   // already there
    const std::string a = (dir / "a").string(), b = (dir / "b").string();
    { std::ofstream(a) << "new"; std::ofstream(b) << "old"; }
    CHECK(plat::replace_file(a, b));
    CHECK(!fs::exists(a));
    std::ifstream f(b); std::string got; f >> got;
    CHECK(got == "new");
}

// ---------------------------------------------------------------- the sound board's sample window

// bit 4 of the control word shows the upper 8 MB of a big sample ROM in the
// whole window; bit 5 (always set by the games) does nothing to it
static void test_sample_bank() {
    for (const int mb : {8, 12, 16}) {
        const fs::path dir = temp_dir() / ("bank" + std::to_string(mb));
        fs::create_directories(dir);
        { std::ofstream f(dir / "snd_prog.bin", std::ios::binary); f << std::string(0x80000, '\0'); }
        {   // each megabyte filled with its number + 1
            std::ofstream f(dir / "snd_samples.bin", std::ios::binary);
            for (int i = 0; i < mb; i++) f << std::string(0x100000, char(i + 1));
        }
        m3::SoundBoard s;
        std::string err;
        CHECK(s.load(dir.string(), err));
        for (const uint16_t ctrl : {0x00, 0x20, 0x10, 0x3e}) {
            s.write16(0x400000, ctrl);
            const int first = (ctrl & 0x10) && mb > 8 ? 8 : 0;
            for (int i = 0; i < 8; i++) {
                const int n = first + i < mb ? first + i + 1 : 0;   // past the ROM: 0
                CHECK_EQ(int(s.read16(0x800000 + uint32_t(i) * 0x100000)), n * 0x101);
                CHECK_EQ(int(s.read16(0x8ffffe + uint32_t(i) * 0x100000)), n * 0x101);
            }
        }
    }
}

// ---------------------------------------------------------------- the arcade looks

// no game registered: the core knows no set (core split step 5c1)
static void test_arcade_look() {
    CHECK(ui::logo_frame("nosuchset") == 0 && !ui::has_game_font("nosuchset") && ui::title_frame("nosuchset") == 0);
    CHECK(ui::logo_version("nosuchset") == 1 && ui::title_centre_x("nosuchset") == 0.5f);
    CHECK(ui::logo_frame("dayto2pe") == 0 && !ui::has_game_font("dayto2pe"));
}

// ---------------------------------------------------------------- the picture

// which viewport's scroll fog is shown (TECHNICAL 5 "Scroll fog")
static void test_scroll_fog() {
    using namespace m3;
    auto vp = [](int pri, float red, float scroll) {
        FogViewport f{};
        f.v.priority = pri; f.v.fog[0] = red; f.v.fog_ambient = 0.5f; f.v.w = 496; f.v.h = 384;
        f.scroll = scroll;
        return f;
    };
    CHECK(scroll_fog_of({}).alpha == 0);
    // no fog of its colour on: not shown
    FogViewport a = vp(1, 1.0f, 0.25f);
    CHECK(scroll_fog_of({a}).alpha == 0);
    // depth fog on: shown, by its ambient, with no spotlight even if one is set
    a.v.fog_density = 0.001f; a.v.fog_spot = 4; a.v.fog_spot_level = 1;
    ScrollFog s = scroll_fog_of({a});
    CHECK(s.alpha == 0.25f && s.rgb[0] == 0.5f && s.spot_rgb[0] == 0 && s.w == 496);
    // only the spotlight on fog: shown, with it, in its colour's bits
    a.v.fog_density = 0;
    s = scroll_fog_of({a});
    CHECK(s.alpha == 0.25f && s.spot_rgb[0] == 1.0f && s.spot_rgb[1] == 0);
    // the lowest priority first, there the thickest; switched on by another viewport of its colour
    FogViewport b = vp(0, 0.5f, 0.1f), c = vp(0, 0.5f, 0.2f), d = vp(3, 0.5f, 0);
    CHECK(scroll_fog_of({a, b, c}).alpha == 0);
    d.scroll_attenuation = 1;
    CHECK(scroll_fog_of({a, b, c, d}).alpha == 0.2f);
}

// the tile layers' colour offsets and a photograph's sides (TECHNICAL 5)
static void test_tile_layers() {
    using namespace m3;
    TileMem m;
    auto put32 = [](std::vector<uint8_t>& v, size_t at, uint32_t x) { for (int i = 0; i < 4; i++) v[at + i] = uint8_t(x >> (8 * i)); };
    // layer 0, 8 bits a pixel, every tile pattern 0, whose pixels are all colour 1 (mid grey)
    std::fill(m.char_ram.begin(), m.char_ram.begin() + 64, 1);
    put32(m.palette_ram, 0, 0x8000);
    put32(m.palette_ram, 4, 16 | 16 << 5 | 16 << 10);
    m.layer_scroll[0] = m.layer_scroll[1] = 0;
    reinterpret_cast<uint8_t*>(&m.layer_scroll[0])[7] = 0x80;   // enable, whichever half is layer 0's
    reinterpret_cast<uint8_t*>(&m.layer_scroll[0])[3] = 0x80;
    reinterpret_cast<uint8_t*>(&m.layer_scroll[0])[4] = 0x80;
    reinterpret_cast<uint8_t*>(&m.layer_scroll[0])[0] = 0x80;
    auto pixel = [&](int width) {
        std::vector<uint32_t> out(size_t(width) * TileGen::H, 0);
        TileGen::draw(m.src(), false, out.data(), width);
        return out[size_t(200) * width + width / 2];
    };
    for (int width : {TileGen::W, 768}) {
        m.colour_offset[0] = m.colour_offset[1] = 0;
        CHECK(pixel(width) == 0xff848484u);
        m.colour_offset[0] = m.colour_offset[1] = 0x7c7c7c00u;   // white
        CHECK(pixel(width) == 0xffffffffu);
        m.colour_offset[0] = m.colour_offset[1] = 0x80808000u;   // black, still drawn
        CHECK(pixel(width) == 0xff000000u);
        m.colour_offset[0] = m.colour_offset[1] = 0x7c000000u;   // red alone: the top byte
        CHECK(pixel(width) == 0xff8484ffu);
    }
}

// smooth motion (TECHNICAL 5b): a shadow pressed flat on the road moves with
// what casts it, a head of another model each picture with the car it is in
static void test_smooth_between() {
    auto scene = [](float car, float eye, uint64_t head) {   // the car's and the camera's place along z
        m3::Scene s;
        s.unit = 10;
        s.viewports.resize(1);
        auto add = [&](uint64_t key, float up, float shear, float x, float z) {
            m3::SceneInstance in{};
            in.key = key;
            const float m[4][3] = {{1, 0, 0}, {shear, up, shear}, {0, 0, 1}, {x, 0, z}};
            std::memcpy(in.m, m, sizeof m);
            in.first_opaque = uint32_t(s.opaque.size()); in.opaque_count = 1;
            m3::SceneVertex v{};   // the model's (2, 3, 4)
            for (int j = 0; j < 3; j++) v.pos[j] = 2 * m[0][j] + 3 * m[1][j] + 4 * m[2][j] + m[3][j];
            s.opaque.push_back(v);
            in.caster = true;   // its side turned away from the eye, for the shadow map: with it
            in.first_hidden = uint32_t(s.hidden.size()); in.hidden_count = 1;
            s.hidden.push_back(v);
            s.instances.push_back(in);
        };
        for (int i = 0; i < 6; i++) add(100 + uint64_t(i), 1, 0, float(i * 9), 100 - eye);   // still scenery
        add(1, 1, 0, 5, 60 + car - eye);        // the car
        add(head, 1, 0, 6, 61 + car - eye);     // the head
        add(2, 0, 0.7f, 5, 60 + car - eye);     // the shadow
        return s;
    };
    const m3::Scene a = scene(0, 0, 50), b = scene(6, 5, 51);
    m3::Scene out;
    CHECK(m3::scene_between(a, b, 0.5f, out));
    CHECK_EQ(out.opaque.size(), b.opaque.size());
    CHECK_EQ(out.hidden.size(), b.hidden.size());
    for (size_t i = 0; i < out.opaque.size(); i++)
        for (int j = 0; j < 3; j++) {
            CHECK(std::fabs(out.opaque[i].pos[j] - (a.opaque[i].pos[j] + b.opaque[i].pos[j]) / 2) < 1e-3f);
            CHECK(out.hidden[i].pos[j] == out.opaque[i].pos[j]);
        }
    // motion blur's (TECHNICAL 5t): the camera's motion, and the car's own
    CHECK(!out.motion.on);
    CHECK(m3::scene_between(a, b, 1.0f, out, true));
    CHECK(out.motion.on); CHECK(std::fabs(out.motion.camera[3][2] - 5) < 1e-3f);
    bool car = false;
    for (const auto& m : out.motion.movers) { CHECK(m.instance >= 6); if (m.instance == 6) { car = true; CHECK(std::fabs(m.back[3][2] + 1) < 1e-3f); } }
    CHECK(car);
    m3::Scene mine = b;   // the car the eye follows: stands still, whatever it does
    mine.instances[6].followed = true;
    CHECK(m3::scene_between(a, mine, 1.0f, out, true));
    car = false;
    for (const auto& m : out.motion.movers) if (m.instance == 6) { CHECK(!car); car = true; CHECK(m.back[3][2] == 0 && m.back[0][0] == 1 && m.back[1][0] == 0); }
    CHECK(car);
    // sparks: new see-through things of their own light, longer than wide, stand still; smoke (square), what is lit and a fence (there before) do not
    auto quad = [](m3::Scene& s, uint64_t key, float w, float h, uint32_t flags) {
        m3::SceneInstance in{};
        in.key = key;
        for (int j = 0; j < 3; j++) in.m[j][j] = 1;
        in.m[3][0] = 3; in.m[3][2] = 40;
        in.first_alpha = uint32_t(s.alpha.size()); in.alpha_count = 6;
        const float at[6][2] = {{0, 0}, {w, 0}, {w, h}, {0, 0}, {w, h}, {0, h}};
        for (auto& c : at) { m3::SceneVertex v{}; v.pos[0] = 3 + c[0]; v.pos[1] = c[1]; v.pos[2] = 40; v.flags = flags; s.alpha.push_back(v); }
        s.instances.push_back(in);
    };
    const uint32_t own = 0x0a001071, lit = own | 1u << 28;
    m3::Scene before = a, now = b;
    quad(before, 300, 5, 1, own); quad(now, 300, 5, 1, own);
    const uint32_t spark = uint32_t(now.instances.size());
    quad(now, 301, 5, 1, own); quad(now, 302, 1, 1, own); quad(now, 303, 5, 1, lit);
    CHECK(m3::scene_between(before, now, 1.0f, out, true));
    CHECK_EQ(out.motion.streaks.size(), size_t(1));
    CHECK(!out.motion.streaks.empty() && out.motion.streaks[0] == spark);
}

// a car that sweeps close past the eye (TECHNICAL 5b): its wheel jumps by the
// rule, its body does not: the wheel stays on the car. A camera cut stays one
static void test_smooth_near() {
    auto scene = [](float car, float wheel_off) {
        m3::Scene s;
        s.viewports.resize(1);
        auto add = [&](uint64_t key, float x, float z) {
            m3::SceneInstance in{};
            in.key = key;
            const float m[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {x, 0, z}};
            std::memcpy(in.m, m, sizeof m);
            in.first_opaque = uint32_t(s.opaque.size()); in.opaque_count = 1;
            m3::SceneVertex v{};
            std::memcpy(v.pos, m[3], sizeof v.pos);
            s.opaque.push_back(v);
            s.instances.push_back(in);
        };
        for (int i = 0; i < 8; i++) add(100 + uint64_t(i), float(i * 9), -100);   // still scenery
        add(1, 0, -4 + car);                   // the body
        add(2, 0, -2.5f + car + wheel_off);    // a wheel
        return s;
    };
    m3::Scene out;
    const m3::Scene a = scene(0, 0), b = scene(1.1f, 0), other = scene(1.1f, 1.0f);
    CHECK(m3::scene_between(a, b, 0.5f, out));
    CHECK(std::fabs(out.opaque[8].pos[2] + 3.45f) < 1e-3f);
    CHECK(std::fabs(out.opaque[9].pos[2] + 1.95f) < 1e-3f);
    CHECK(m3::scene_between(a, other, 0.5f, out));   // not where the body says: another thing, left where it is
    CHECK(std::fabs(out.opaque[9].pos[2] + 0.4f) < 1e-3f);
}

// a burnout: most of the car's viewport is smoke and tyres that jump, its body
// parts agree with the road's camera: no cut (TECHNICAL 5b)
static void test_smooth_burnout() {
    auto scene = [](float road, float puffs) {
        m3::Scene s;
        s.viewports.resize(2);
        auto add = [&](uint64_t key, uint32_t vp, float x, float z) {
            m3::SceneInstance in{};
            in.key = key;
            in.viewport = vp;
            const float m[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {x, 0, z}};
            std::memcpy(in.m, m, sizeof m);
            in.first_opaque = uint32_t(s.opaque.size()); in.opaque_count = 1;
            m3::SceneVertex v{};
            std::memcpy(v.pos, m[3], sizeof v.pos);
            s.opaque.push_back(v);
            s.instances.push_back(in);
        };
        for (int i = 0; i < 12; i++) add(100 + uint64_t(i), 0, float(i * 9), -100 + road);
        for (int i = 0; i < 5; i++) add(200 + uint64_t(i), 1, float(i) * 0.2f, -4 + road * 0.1f);   // the body
        for (int i = 0; i < 9; i++) add(300 + uint64_t(i), 1, float(i * 40) + puffs, -60);           // the smoke
        return s;
    };
    m3::Scene out;
    CHECK(m3::scene_between(scene(0, 0), scene(1, 300), 0.5f, out));
    CHECK(std::fabs(out.opaque[12].pos[2] + 3.95f) < 1e-3f);   // between, not as the newer frame (-3.9)
}

// --pipe's ranges and command (tools/picture_pipe.h)
static void picture_pipe() {
    std::vector<m3::PictureRange> r;
    CHECK(m3::parse_ranges("100-200,300,310-311", r));
    CHECK_EQ(r.size(), size_t(3));
    CHECK(r[0].from == 100 && r[0].until == 200 && r[1].from == 300 && r[1].until == 300 && r[2].until == 311);
    for (const char* bad : {"", "a", "5-", "9-5", "1-5,5-9", "1-5,", "1-5 ", "7,3"}) CHECK(!m3::parse_ranges(bad, r));
    CHECK(m3::pipe_command("x -s {size} -r {rate} {from}.mp4 {from}-{until}", {7, 9}, 640, 360, "3/2") == "x -s 640x360 -r 3/2 7.mp4 7-9");
#ifndef _WIN32
    m3::PicturePipe p;
    m3::parse_ranges("2-3,5", p.ranges);
    p.command = "cat > '" + (temp_dir() / "pipe").string() + "{from}'";
    const uint32_t px[2] = {0x04030201u, 0x08070605u};
    for (uint64_t f = 1; f < 7; f++) if (p.wants(f)) p.put(f, px, 2, 1);
    CHECK(!p.failed);
    CHECK_EQ(p.pictures, uint64_t(3));
    CHECK_EQ(fs::file_size(temp_dir() / "pipe2"), uintmax_t(16));
    CHECK_EQ(fs::file_size(temp_dir() / "pipe5"), uintmax_t(8));
    m3::PicturePipe q;
    q.ranges = {{1, 1}}; q.command = "cat > /dev/null; exit 3";
    q.put(1, px, 2, 1);
    CHECK(q.failed);
#endif
}

// the wet road's ground (Scene::mark_wet): level or banked, seen from above, no car's, not the HUD's
static void test_wet_ground() {
    m3::Scene s;
    s.viewports.resize(2);
    s.viewports[0].priority = 0; s.viewports[1].priority = 3;
    auto add = [&](uint32_t vp, bool dry, std::initializer_list<std::array<float, 3>> tri) {
        m3::SceneInstance in{};
        in.viewport = vp; in.dry = dry; in.first_opaque = uint32_t(s.opaque.size()); in.opaque_count = 3;
        for (const auto& p : tri) { m3::SceneVertex v{}; std::copy(p.begin(), p.end(), v.pos); s.opaque.push_back(v); }
        s.instances.push_back(in);
    };
    add(0, false, {{0, -1, -5}, {1, -1, -5}, {0, -1, -9}});     // 0 the road
    add(0, false, {{0, -1, -5}, {0, -1, -9}, {1, -1, -5}});     // 1 the same, wound the other way
    add(0, true, {{0, -1, -5}, {1, -1, -5}, {0, -1, -9}});      // 2 a car's
    add(1, false, {{0, -1, -5}, {1, -1, -5}, {0, -1, -9}});     // 3 the HUD's
    add(0, false, {{0, 3, -5}, {1, 3, -5}, {0, 3, -9}});        // 4 a roof, from below
    add(0, false, {{0, -1, -9}, {1, -1, -9}, {0, 4, -9}});      // 5 a wall
    add(0, false, {{5, -1, -5}, {5, -1, -9}, {15, 4.5f, -5}});  // 6 a bank (29 degrees) that rises over the eye
    s.mark_wet();
    for (const auto& v : s.opaque) CHECK(!(v.tex0 & m3::WET_GROUND));   // (off: nothing)
    s.wet.on = true;
    for (int i = 0; i < 3; i++) s.wet.world[i][i] = 1;
    s.mark_wet();
    const bool want[7] = {true, true, false, false, false, false, true};
    for (size_t i = 0; i < 7; i++) for (size_t k = 0; k < 3; k++) CHECK_EQ((s.opaque[3 * i + k].tex0 & m3::WET_GROUND) != 0, want[i]);
}

// a headlight's way packed into a float and back, as model.frag's point_lights unpacks it
static void test_spot_way() {
    for (int i = 0; i < 400; i++) {
        const float a = float(i) * 0.7f, h = float(i % 41) / 20.0f - 1.0f, r = std::sqrt(std::max(0.0f, 1 - h * h));
        const float w[3] = {r * std::cos(a), h, r * std::sin(a)}, p = m3::spot_way(w);
        CHECK(p >= 1.0f && p <= 16777216.0f);
        float u[3];
        m3::spot_unpack(p, u);
        CHECK(u[0] * w[0] + u[1] * w[1] + u[2] * w[2] > 0.99999f);
    }
}

int main(int argc, char** argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    return run_tests(argc, argv, {
        {"ppc", test_ppc},
        {"fuzz", [&] { if (only == "fuzz" && argc > 2) test_fuzz(atoi(argv[2]), argc > 3 ? uint32_t(strtoul(argv[3], nullptr, 0)) : 1); else test_fuzz(); }},
        {"crt", test_crt},
        {"limiter", test_limiter},
        {"settings", test_settings},
        {"arcade_look", test_arcade_look},
        {"scroll_fog", test_scroll_fog},
        {"tile_layers", test_tile_layers},
        {"smooth_between", test_smooth_between}, {"smooth near", test_smooth_near}, {"smooth burnout", test_smooth_burnout},
        {"wet_ground", test_wet_ground}, {"spot_way", test_spot_way},
        {"fs", test_fs},
        {"sample_bank", test_sample_bank},
        {"gpu_driver", test_gpu_driver},
        {"picture_pipe", picture_pipe},
    });
}
