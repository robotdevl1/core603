// PowerPC -> C, one basic block (our own code). See ppc_emit.h. Every
// instruction here does exactly what the interpreter's (src/cpu/ppc.cpp)
// does; M3_JIT_CHECK compares the two block by block.
#include "ppc_emit.h"
#include "../cpu/ppc.h"
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace rec {

Layout layout_of_cpu(uint32_t tb_divider) {
    using ppc::State;
    Layout L{};
    L.r = offsetof(State, r); L.f = offsetof(State, f); L.pc = offsetof(State, pc); L.lr = offsetof(State, lr);
    L.ctr = offsetof(State, ctr); L.cr = offsetof(State, cr); L.msr = offsetof(State, msr); L.fpscr = offsetof(State, fpscr);
    L.xer_so = offsetof(State, xer_so); L.xer_ov = offsetof(State, xer_ov); L.xer_ca = offsetof(State, xer_ca);
    L.xer_bc = offsetof(State, xer_bc); L.srr0 = offsetof(State, srr0); L.srr1 = offsetof(State, srr1);
    L.sprg = offsetof(State, sprg); L.dar = offsetof(State, dar); L.dsisr = offsetof(State, dsisr);
    L.dec = offsetof(State, dec); L.sdr1 = offsetof(State, sdr1); L.ear = offsetof(State, ear); L.tb = offsetof(State, tb);
    L.hid0 = offsetof(State, hid0); L.hid1 = offsetof(State, hid1); L.iabr = offsetof(State, iabr); L.pvr = offsetof(State, pvr);
    L.sr = offsetof(State, sr);
    L.tb_divider = tb_divider;
    return L;
}

namespace {
inline uint32_t RD_(uint32_t op) { return (op >> 21) & 31; }
inline uint32_t RA_(uint32_t op) { return (op >> 16) & 31; }
inline uint32_t RB_(uint32_t op) { return (op >> 11) & 31; }
inline uint32_t RC_(uint32_t op) { return (op >> 6) & 31; }
inline uint32_t spr_of(uint32_t op) { return ((op >> 16) & 31) | (((op >> 11) & 31) << 5); }

bool spr_readable(uint32_t spr) {
    switch (spr) {
    case 1: case 8: case 9: case 18: case 19: case 22: case 25: case 26: case 27: case 268: case 269:
    case 272: case 273: case 274: case 275: case 282: case 287: case 1008: case 1009: case 1010:
        return true;
    default: return false;
    }
}
bool spr_writable(uint32_t spr) {
    switch (spr) {
    case 1: case 8: case 9: case 18: case 19: case 26: case 27: case 272: case 273: case 274: case 275:
    case 1008: case 1009:
        return true;
    default: return false;   // DEC, the time base and the rest: the interpreter
    }
}
} // namespace

bool is_branch(uint32_t op) {
    uint32_t po = op >> 26;
    if (po == 16 || po == 18) return true;
    if (po == 19) { uint32_t xo = (op >> 1) & 0x3ff; return xo == 16 || xo == 528; }
    return false;
}

bool translatable(uint32_t op, uint32_t next) {
    uint32_t po = op >> 26;
    switch (po) {
    case 3: case 7: case 8: case 10: case 11: case 12: case 14: case 15: case 16: case 18: case 20: case 21: case 23:
    case 24: case 25: case 26: case 27: case 28: case 29:
        return true;
    case 13:   // addic.: not the delay loop the interpreter skips
        return !(((op & 0xfc00ffffu) == 0x3400ffffu) && RD_(op) == RA_(op) && next == 0x4082fffcu);
    case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39: case 40: case 41: case 42: case 43:
    case 44: case 45: case 46: case 47: case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55:
        return true;
    case 19: {
        uint32_t xo = (op >> 1) & 0x3ff;
        switch (xo) {
        case 0: case 16: case 528: case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449: case 150:
            return true;
        default: return false;   // rfi and the unknown
        }
    }
    case 31: {
        uint32_t xo = (op >> 1) & 0x3ff;
        switch (xo) {
        case 4: case 0: case 32: case 8: case 520: case 10: case 522: case 11: case 75: case 19:
        case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375:
        case 151: case 183: case 215: case 247: case 407: case 439: case 534: case 790: case 662: case 918:
        case 24: case 536: case 792: case 824: case 26: case 28: case 60: case 124: case 284: case 316: case 412:
        case 444: case 476: case 922: case 954: case 40: case 552: case 104: case 616: case 136: case 648:
        case 138: case 650: case 200: case 712: case 202: case 714: case 232: case 744: case 234: case 746:
        case 235: case 747: case 266: case 778: case 459: case 971: case 491: case 1003: case 83: case 144: case 512:
        case 371: case 595: case 659:
        case 54: case 86: case 246: case 278: case 470: case 982: case 306: case 370: case 566: case 598: case 854:
        case 978: case 1010: case 1014:
        case 535: case 567: case 599: case 631: case 663: case 695: case 727: case 759: case 983:
            return true;
        case 339: return spr_readable(spr_of(op));
        case 467: return spr_writable(spr_of(op));
        default: return false;   // tw, lwarx/stwcx., mtmsr, mtsr, string ops, eciwx/ecowx
        }
    }
    case 59:
        switch ((op >> 1) & 31) {
        case 18: case 20: case 21: case 22: case 24: case 25: case 28: case 29: case 30: case 31: return true;
        default: return false;
        }
    case 63: {
        uint32_t xo5 = (op >> 1) & 31;
        if (xo5 >= 18 && xo5 != 24 && xo5 != 27 && xo5 != 19)
            switch (xo5) {
            case 18: case 20: case 21: case 22: case 23: case 25: case 26: case 28: case 29: case 30: case 31: return true;
            default: return false;
            }
        switch ((op >> 1) & 0x3ff) {
        case 0: case 32: case 12: case 14: case 15: case 38: case 70: case 40: case 72: case 136: case 264:
        case 64: case 134: case 583: case 711:
            return true;
        default: return false;
        }
    }
    default: return false;   // twi, sc, the unknown
    }
}

std::string prelude(const Layout& L) {
    std::string s;
    char b[256];
    auto def = [&](const char* n, uint32_t v) { snprintf(b, sizeof b, "#define %s %u\n", n, v); s += b; };
    s += "typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;\n"
         "typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;\n"
         "struct hp { u32 (*bs32)(u32); u32 (*bs16)(u32); u64 (*bs64)(u64); u32 (*ld32)(u8*); u32 (*ld16)(u8*); u64 (*ld64)(u8*);\n"
         "  void (*st32)(u8*, u32); void (*st16)(u8*, u32); void (*st64)(u8*, u64); double (*fromf)(u32); u32 (*tof)(double);\n"
         "  u64 (*dbits)(double); double (*bitsd)(u64); double (*rs)(double); u32 (*fprf)(double); u32 (*clz32)(u32);\n"
         "  int (*codehit)(const u8*, u32, u32); };\n"
         "struct ctx { u8* st; u8** rp; u8** wp; const u8* cb; u32 tbf; void* cpu;\n"
         "  u64 (*rd)(struct ctx*, u32, u32, u32, u32); void (*wr)(struct ctx*, u32, u64, u32, u32, u32); u32 synced, io;\n"
         "  double (*sqrt_fn)(double); u32 (*fctiw_fn)(double, u32); double k[4]; const struct hp* h; };\n"
         "#define sqrt(x) c->sqrt_fn(x)\n"
         "#define K0 (c->k[0])\n#define K1 (c->k[1])\n#define K2P31 (c->k[2])\n#define KM2P31M1 (c->k[3])\n";
    def("O_R", L.r); def("O_F", L.f); def("O_PC", L.pc); def("O_LR", L.lr); def("O_CTR", L.ctr); def("O_CR", L.cr);
    def("O_MSR", L.msr); def("O_FPSCR", L.fpscr); def("O_SO", L.xer_so); def("O_OV", L.xer_ov); def("O_CA", L.xer_ca);
    def("O_BC", L.xer_bc); def("O_SRR0", L.srr0); def("O_SRR1", L.srr1); def("O_SPRG", L.sprg); def("O_DAR", L.dar);
    def("O_DSISR", L.dsisr); def("O_DEC", L.dec); def("O_SDR1", L.sdr1); def("O_EAR", L.ear); def("O_TB", L.tb);
    def("O_HID0", L.hid0); def("O_HID1", L.hid1); def("O_IABR", L.iabr); def("O_PVR", L.pvr); def("O_SR", L.sr);
    def("TBDIV", L.tb_divider);
    s += "#define S32(o) (*(u32*)(st + (o)))\n"
         "#define S64(o) (*(u64*)(st + (o)))\n"
         "#define SD(o) (*(double*)(st + (o)))\n"
         "union fu { u32 u; float f; };\n"
         "union du { u64 u; double d; };\n"
         "#define AI static inline\n"
         "AI u32 bs32(u32 v) { return (v >> 24) | ((v >> 8) & 0xff00u) | ((v << 8) & 0xff0000u) | (v << 24); }\n"
         "AI u32 bs16(u32 v) { return ((v >> 8) & 0xffu) | ((v << 8) & 0xff00u); }\n"
         "AI u64 bs64(u64 v) { return ((u64)bs32((u32)v) << 32) | bs32((u32)(v >> 32)); }\n"
         "AI u32 ld32(u8* p) { return bs32(*(u32*)p); }\n"
         "AI u32 ld16(u8* p) { return bs16(*(u16*)p); }\n"
         "AI u64 ld64(u8* p) { return bs64(*(u64*)p); }\n"
         "AI void st32(u8* p, u32 v) { *(u32*)p = bs32(v); }\n"
         "AI void st16(u8* p, u32 v) { *(u16*)p = (u16)bs16(v); }\n"
         "AI void st64(u8* p, u64 v) { *(u64*)p = bs64(v); }\n"
         "AI double fromf(u32 u) { union fu x; x.u = u; return (double)x.f; }\n"
         "AI u32 tof(double d) { union fu x; x.f = (float)d; return x.u; }\n"
         "AI u64 dbits(double d) { union du x; x.d = d; return x.u; }\n"
         "AI double bitsd(u64 u) { union du x; x.u = u; return x.d; }\n"
         "AI double rs(double d) { return (double)(float)d; }\n"
         "AI u32 fprf(double d) {\n"
         "  u64 b = dbits(d); u32 e = (u32)(b >> 52) & 0x7ffu; u64 m = b & 0xfffffffffffffull; u32 ng = (u32)(b >> 63);\n"
         "  if (e == 0x7ffu) return m ? 0x11u : (ng ? 0x09u : 0x05u);\n"
         "  if (e == 0) return m == 0 ? (ng ? 0x12u : 0x02u) : (ng ? 0x18u : 0x14u);\n"
         "  return ng ? 0x08u : 0x04u;\n}\n"
         "AI u32 clz32(u32 v) { u32 n = 0; if (!v) return 32; while (!(v & 0x80000000u)) { v <<= 1; n++; } return n; }\n"
         // len <= 128 (stmw's most): three 64-byte lines at most, so no loop
         "AI int codehit(const u8* cb, u32 ea, u32 len) {\n"
         "  u32 a = ea >> 6, b = (ea + len - 1) >> 6, m = (a + b) >> 1; if (ea >= 0x800000u) return 0;\n"
         "  return ((cb[a >> 3] >> (a & 7)) | (cb[m >> 3] >> (m & 7)) | (cb[b >> 3] >> (b & 7))) & 1;\n}\n";
    return s;
}

namespace {
// the prelude's helpers, the same in C++ (helper_table)
struct Hp {
    uint32_t (*bs32)(uint32_t); uint32_t (*bs16)(uint32_t); uint64_t (*bs64)(uint64_t);
    uint32_t (*ld32)(uint8_t*); uint32_t (*ld16)(uint8_t*); uint64_t (*ld64)(uint8_t*);
    void (*st32)(uint8_t*, uint32_t); void (*st16)(uint8_t*, uint32_t); void (*st64)(uint8_t*, uint64_t);
    double (*fromf)(uint32_t); uint32_t (*tof)(double); uint64_t (*dbits)(double); double (*bitsd)(uint64_t);
    double (*rs)(double); uint32_t (*fprf)(double); uint32_t (*clz32)(uint32_t); int (*codehit)(const uint8_t*, uint32_t, uint32_t);
};
uint32_t h_bs32(uint32_t v) { return __builtin_bswap32(v); }
uint32_t h_bs16(uint32_t v) { return ((v >> 8) & 0xffu) | ((v << 8) & 0xff00u); }
uint64_t h_bs64(uint64_t v) { return __builtin_bswap64(v); }
uint32_t h_ld32(uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
uint32_t h_ld16(uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return h_bs16(v); }
uint64_t h_ld64(uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return __builtin_bswap64(v); }
void h_st32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
void h_st16(uint8_t* p, uint32_t v) { uint16_t w = uint16_t(h_bs16(v)); memcpy(p, &w, 2); }
void h_st64(uint8_t* p, uint64_t v) { v = __builtin_bswap64(v); memcpy(p, &v, 8); }
double h_fromf(uint32_t u) { float f; memcpy(&f, &u, 4); return double(f); }
uint32_t h_tof(double d) { float f = float(d); uint32_t u; memcpy(&u, &f, 4); return u; }
uint64_t h_dbits(double d) { uint64_t u; memcpy(&u, &d, 8); return u; }
double h_bitsd(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }
double h_rs(double d) { return double(float(d)); }
uint32_t h_fprf(double d) {
    uint64_t b = h_dbits(d); uint32_t e = uint32_t(b >> 52) & 0x7ffu; uint64_t m = b & 0xfffffffffffffull; uint32_t ng = uint32_t(b >> 63);
    if (e == 0x7ffu) return m ? 0x11u : (ng ? 0x09u : 0x05u);
    if (e == 0) return m == 0 ? (ng ? 0x12u : 0x02u) : (ng ? 0x18u : 0x14u);
    return ng ? 0x08u : 0x04u;
}
uint32_t h_clz32(uint32_t v) { return v ? uint32_t(__builtin_clz(v)) : 32u; }
int h_codehit(const uint8_t* cb, uint32_t ea, uint32_t len) {
    uint32_t a = ea >> 6, b = (ea + len - 1) >> 6, m = (a + b) >> 1;
    if (ea >= 0x800000u) return 0;
    return ((cb[a >> 3] >> (a & 7)) | (cb[m >> 3] >> (m & 7)) | (cb[b >> 3] >> (b & 7))) & 1;
}
const Hp hp_table{h_bs32, h_bs16, h_bs64, h_ld32, h_ld16, h_ld64, h_st32, h_st16, h_st64, h_fromf, h_tof,
                  h_dbits, h_bitsd, h_rs, h_fprf, h_clz32, h_codehit};
const char* const hp_names[] = {"bs32", "bs16", "bs64", "ld32", "ld16", "ld64", "st32", "st16", "st64", "fromf", "tof", "dbits", "bitsd", "rs", "fprf", "clz32", "codehit"};

struct Emitter {
    const Layout& L;
    uint32_t pc0;
    std::string body;
    uint32_t gpr_used = 0, gpr_wr = 0, fpr_used = 0, fpr_wr = 0;
    bool cr = false, ca = false, so = false, ov = false, bc = false, lr = false, ctr = false, fpscr = false;
    bool cr_w = false, ca_w = false, so_w = false, ov_w = false, bc_w = false, lr_w = false, ctr_w = false, fpscr_w = false;
    bool fl_pending = false;   // an FPRF result waiting in `fl`
    bool fp_checked = false;   // MSR[FP] tested (it cannot change inside a block)
    bool tb_used = false;
    int idx = 0;               // the instruction being emitted
    bool ended = false;        // a branch set npc

    explicit Emitter(const Layout& l, uint32_t pc) : L(l), pc0(pc) {}

    void E(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        char b[512];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(b, sizeof b, fmt, ap);
        va_end(ap);
        body += "  ";
        body += b;
        body += "\n";
    }
    // registers (as C locals); r() reads, w() writes
    std::string r(uint32_t n) { gpr_used |= 1u << n; return "r" + std::to_string(n); }
    std::string w(uint32_t n) { gpr_used |= 1u << n; gpr_wr |= 1u << n; return "r" + std::to_string(n); }
    std::string r0(uint32_t n) { return n ? r(n) : std::string("0u"); }   // (rA|0)
    std::string fr(uint32_t n) { fpr_used |= 1u << n; return "f" + std::to_string(n); }
    std::string fw(uint32_t n) { fpr_used |= 1u << n; fpr_wr |= 1u << n; return "f" + std::to_string(n); }
    const char* CR() { cr = true; return "cr"; }
    const char* CRW() { cr = cr_w = true; return "cr"; }
    const char* SO() { so = true; return "so"; }
    const char* CA() { ca = true; return "ca"; }
    const char* CAW() { ca = ca_w = true; return "ca"; }
    const char* FPSCR() { fpscr = true; return "fpscr"; }
    const char* FPSCRW() { fpscr = fpscr_w = true; return "fpscr"; }

    uint32_t pc() const { return pc0 + 4u * uint32_t(idx); }
    // stop before this instruction: the interpreter runs it
    std::string bail() {
        char b[160];
        std::string flush;
        if (fl_pending) { FPSCRW(); flush = "fpscr = (fpscr & ~0x1f000u) | (fprf(fl) << 12); "; }
        snprintf(b, sizeof b, "{ %sn = %d; npc = 0x%08xu; goto out; }", flush.c_str(), idx, pc());
        return b;
    }
    void flush_fl() {
        if (!fl_pending) return;
        FPSCRW();
        E("fpscr = (fpscr & ~0x1f000u) | (fprf(fl) << 12);");
        fl_pending = false;
    }
    void set_cr0(const std::string& v) {
        CRW(); SO();
        E("cr = (cr & 0x0fffffffu) | ((((s32)(%s) < 0 ? 8u : (%s) ? 4u : 2u) | so) << 28);", v.c_str(), v.c_str());
    }
    void set_crf(uint32_t field, const std::string& c) {   // c: an expression 8/4/2
        CRW(); SO();
        uint32_t sh = (7 - field) * 4;
        E("cr = (cr & ~(15u << %u)) | (((%s) | so) << %u);", sh, c.c_str(), sh);
    }
    void ovf(uint32_t op, const std::string& cond) {   // OE: XER[OV], XER[SO]
        if (!(op & 0x400)) return;
        ov = ov_w = so = so_w = true;
        E("ov = (%s) ? 1u : 0u; so |= ov;", cond.c_str());
    }
    void fpcheck() {
        if (fp_checked) return;
        fp_checked = true;
        E("if (!(S32(O_MSR) & 0x2000u)) %s", bail().c_str());
    }
    void fpres(const std::string& d) {   // a result that sets FPRF
        E("fl = %s;", d.c_str());
        fl_pending = true;
    }
    void set_cr1() {   // CR1 from FPSCR[0:3] (not FPRF: no flush needed)
        CRW(); FPSCR();
        E("cr = (cr & 0xf0ffffffu) | ((fpscr >> 28) << 24);");
    }

    // memory: the page table, the alignment within the page; stores also
    // stop on a line holding translated code
    // a device access (or one across a page) done by the board's bus, with
    // the CPU's clock brought to this instruction; the block then leaves
    // after it (an interrupt, a page change: the dispatcher sees them next)
    std::string io_exit() {
        char b[200];
        std::string flush;
        if (fl_pending) { FPSCRW(); flush = "fpscr = (fpscr & ~0x1f000u) | (fprf(fl) << 12); "; }
        snprintf(b, sizeof b, "{ %sc->io = 1; n = %d; npc = 0x%08xu; goto out; }", flush.c_str(), idx + 1, pc() + 4);
        return b;
    }
    void load(const std::string& ea, int size, const std::string& dst_expr_fmt) {
        // dst_expr_fmt: statements with %s for the loaded value
        const char* ld = size == 1 ? "(u32)p[ea & 0xffffu]" : size == 2 ? "ld16(p + (ea & 0xffffu))"
                       : size == 4 ? "ld32(p + (ea & 0xffffu))" : "ld64(p + (ea & 0xffffu))";
        char io[160];
        snprintf(io, sizeof io, size == 8 ? "c->rd(c, ea, 8u, %du, 0x%08xu)" : "(u32)c->rd(c, ea, %du, %du, 0x%08xu)",
                 size == 8 ? idx : size, size == 8 ? pc() : uint32_t(idx), pc());
        char b[512];
        E("{ u32 ea = %s; u8* p = rp[ea >> 16];", ea.c_str());
        E("  if (!p || (ea & 0xffffu) > %du) { if (!c->rd) %s", 0x10000 - size, bail().c_str());
        snprintf(b, sizeof b, dst_expr_fmt.c_str(), io);
        E("    %s %s }", b, io_exit().c_str());
        snprintf(b, sizeof b, dst_expr_fmt.c_str(), ld);
        E("  %s }", b);
    }
    void store(const std::string& ea, int size, const std::string& val, const std::string& after = {}) {
        E("{ u32 ea = %s; u8* p = wp[ea >> 16];", ea.c_str());
        E("  if (codehit(cb, ea, %d)) %s", size, bail().c_str());
        E("  if (!p || (ea & 0xffffu) > %du) { if (!c->wr) %s", 0x10000 - size, bail().c_str());
        E("    c->wr(c, ea, (u64)(%s), %du, %du, 0x%08xu); %s %s }", val.c_str(), size, idx, pc(), after.c_str(), io_exit().c_str());
        if (size == 1) E("  p[ea & 0xffffu] = (u8)(%s); %s }", val.c_str(), after.c_str());
        else if (size == 2) E("  st16(p + (ea & 0xffffu), %s); %s }", val.c_str(), after.c_str());
        else if (size == 4) E("  st32(p + (ea & 0xffffu), %s); %s }", val.c_str(), after.c_str());
        else E("  st64(p + (ea & 0xffffu), %s); %s }", val.c_str(), after.c_str());
    }
    std::string ea_d(uint32_t op) {
        char b[64]; snprintf(b, sizeof b, "%s + 0x%08xu", r0(RA_(op)).c_str(), uint32_t(int32_t(int16_t(op & 0xffff)))); return b;
    }
    std::string ea_du(uint32_t op) {
        char b[64]; snprintf(b, sizeof b, "%s + 0x%08xu", r(RA_(op)).c_str(), uint32_t(int32_t(int16_t(op & 0xffff)))); return b;
    }
    std::string ea_x(uint32_t op) { return r0(RA_(op)) + " + " + r(RB_(op)); }
    std::string ea_xu(uint32_t op) { return r(RA_(op)) + " + " + r(RB_(op)); }

    // the time base and DEC as the interpreter would see them before this instruction
    std::string ticks() { tb_used = true; char b[64]; snprintf(b, sizeof b, "((tbf + %du) / TBDIV)", idx); return b; }

    void trap(uint32_t to, const std::string& a, const std::string& b) {
        std::string c;
        auto add = [&](const std::string& t) { c += c.empty() ? t : " || " + t; };
        if (to & 16) add("(s32)" + a + " < (s32)" + b);
        if (to & 8) add("(s32)" + a + " > (s32)" + b);
        if (to & 4) add(a + " == " + b);
        if (to & 2) add(a + " < " + b);
        if (to & 1) add(a + " > " + b);
        if (!c.empty()) E("if (%s) %s", c.c_str(), bail().c_str());
    }
    void insn(uint32_t op);
    void op19(uint32_t op);
    void op31(uint32_t op);
    void op59(uint32_t op);
    void op63(uint32_t op);
    void branch_to(const std::string& cond, const std::string& target, bool link) {
        if (link) { lr = lr_w = true; }
        if (cond.empty()) E("npc = %s;", target.c_str());
        else E("npc = (%s) ? (%s) : 0x%08xu;", cond.c_str(), target.c_str(), pc() + 4);
        if (link) E("lr = 0x%08xu;", pc() + 4);
        ended = true;
    }
    // BO/BI condition (CTR already decremented if asked)
    std::string bcond(uint32_t bo, uint32_t bi, bool use_ctr) {
        std::string c;
        if (use_ctr && !(bo & 4)) { ctr = true; c = (bo & 2) ? "ctr == 0" : "ctr != 0"; }
        if (!(bo & 16)) {
            CR();
            char b[64];
            snprintf(b, sizeof b, "((cr >> %u) & 1u) == %uu", 31 - bi, (bo >> 3) & 1);
            c = c.empty() ? std::string(b) : "(" + c + ") && (" + b + ")";
        }
        return c;
    }
};

std::string hex(uint32_t v) { char b[16]; snprintf(b, sizeof b, "0x%08xu", v); return b; }
std::string rotl_const(const std::string& v, uint32_t n) {
    if (n == 0) return v;
    char b[128]; snprintf(b, sizeof b, "((%s << %u) | (%s >> %u))", v.c_str(), n, v.c_str(), 32 - n); return b;
}
uint32_t mask_of(uint32_t mb, uint32_t me) {
    uint32_t a = 0xffffffffu >> mb;
    uint32_t b = me == 31 ? 0xffffffffu : ~(0xffffffffu >> (me + 1));
    return mb <= me ? (a & b) : (a | b);
}

void Emitter::insn(uint32_t op) {
    const uint32_t rd = RD_(op), ra = RA_(op), rb = RB_(op);
    const uint32_t simm = uint32_t(int32_t(int16_t(op & 0xffff))), uimm = op & 0xffff;
    switch (op >> 26) {
    case 3: trap(rd, r(ra), hex(simm)); break;   // twi: the interpreter takes the trap
    case 7: E("%s = (u32)((s32)%s * (s32)%s);", w(rd).c_str(), r(ra).c_str(), hex(simm).c_str()); break;
    case 8: E("{ u32 a = %s; %s = %s - a; %s = (u32)(((u64)(~a) + %s + 1) >> 32); }", r(ra).c_str(), w(rd).c_str(),
              hex(simm).c_str(), CAW(), hex(simm).c_str()); break;
    case 10: set_crf(rd >> 2, r(ra) + " < " + hex(uimm) + " ? 8u : " + r(ra) + " > " + hex(uimm) + " ? 4u : 2u"); break;
    case 11: set_crf(rd >> 2, "(s32)" + r(ra) + " < (s32)" + hex(simm) + " ? 8u : (s32)" + r(ra) + " > (s32)" + hex(simm) + " ? 4u : 2u"); break;
    case 12: case 13:
        E("{ u32 a = %s, d = a + %s; %s = d < a; %s = d; }", r(ra).c_str(), hex(simm).c_str(), CAW(), w(rd).c_str());
        if (op >> 26 == 13) set_cr0(w(rd));
        break;
    case 14: E("%s = %s + %s;", w(rd).c_str(), r0(ra).c_str(), hex(simm).c_str()); break;
    case 15: E("%s = %s + %s;", w(rd).c_str(), r0(ra).c_str(), hex(uimm << 16).c_str()); break;
    case 16: {
        uint32_t bo = rd, bi = ra;
        if (!(bo & 4)) { ctr = ctr_w = true; E("ctr--;"); }
        uint32_t t = uint32_t(int32_t(int16_t(op & 0xfffc)));
        if (!(op & 2)) t += pc();
        branch_to(bcond(bo, bi, true), hex(t), op & 1);
        break;
    }
    case 18: {
        uint32_t t = uint32_t((int32_t(op << 6) >> 6) & ~3);
        if (!(op & 2)) t += pc();
        branch_to("", hex(t), op & 1);
        break;
    }
    case 19: op19(op); break;
    case 20: {
        uint32_t m = mask_of((op >> 6) & 31, (op >> 1) & 31);
        E("%s = (%s & %s) | (%s & %s);", w(ra).c_str(), rotl_const(r(rd), rb).c_str(), hex(m).c_str(), r(ra).c_str(), hex(~m).c_str());
        if (op & 1) set_cr0(r(ra));
        break;
    }
    case 21: {
        uint32_t m = mask_of((op >> 6) & 31, (op >> 1) & 31);
        E("%s = %s & %s;", w(ra).c_str(), rotl_const(r(rd), rb).c_str(), hex(m).c_str());
        if (op & 1) set_cr0(r(ra));
        break;
    }
    case 23: {
        uint32_t m = mask_of((op >> 6) & 31, (op >> 1) & 31);
        E("{ u32 v = %s, n = %s & 31u; %s = (n ? ((v << n) | (v >> (32u - n))) : v) & %s; }", r(rd).c_str(), r(rb).c_str(),
          w(ra).c_str(), hex(m).c_str());
        if (op & 1) set_cr0(r(ra));
        break;
    }
    case 24: E("%s = %s | %s;", w(ra).c_str(), r(rd).c_str(), hex(uimm).c_str()); break;
    case 25: E("%s = %s | %s;", w(ra).c_str(), r(rd).c_str(), hex(uimm << 16).c_str()); break;
    case 26: E("%s = %s ^ %s;", w(ra).c_str(), r(rd).c_str(), hex(uimm).c_str()); break;
    case 27: E("%s = %s ^ %s;", w(ra).c_str(), r(rd).c_str(), hex(uimm << 16).c_str()); break;
    case 28: E("%s = %s & %s;", w(ra).c_str(), r(rd).c_str(), hex(uimm).c_str()); set_cr0(r(ra)); break;
    case 29: E("%s = %s & %s;", w(ra).c_str(), r(rd).c_str(), hex(uimm << 16).c_str()); set_cr0(r(ra)); break;
    case 31: op31(op); break;
    case 32: load(ea_d(op), 4, w(rd) + " = %s;"); break;
    case 33: load(ea_du(op), 4, w(rd) + " = %s; " + w(ra) + " = ea;"); break;
    case 34: load(ea_d(op), 1, w(rd) + " = %s;"); break;
    case 35: load(ea_du(op), 1, w(rd) + " = %s; " + w(ra) + " = ea;"); break;
    case 36: store(ea_d(op), 4, r(rd)); break;
    case 37: store(ea_du(op), 4, r(rd), w(ra) + " = ea;"); break;
    case 38: store(ea_d(op), 1, r(rd)); break;
    case 39: store(ea_du(op), 1, r(rd), w(ra) + " = ea;"); break;
    case 40: load(ea_d(op), 2, w(rd) + " = %s;"); break;
    case 41: load(ea_du(op), 2, w(rd) + " = %s; " + w(ra) + " = ea;"); break;
    case 42: load(ea_d(op), 2, w(rd) + " = (u32)(s32)(s16)(%s);"); break;
    case 43: load(ea_du(op), 2, w(rd) + " = (u32)(s32)(s16)(%s); " + w(ra) + " = ea;"); break;
    case 44: store(ea_d(op), 2, r(rd)); break;
    case 45: store(ea_du(op), 2, r(rd), w(ra) + " = ea;"); break;
    case 46: {   // lmw: one page check for the whole run
        uint32_t cnt = 32 - rd;
        E("{ u32 ea = %s; u8* p = rp[ea >> 16]; if (!p || (ea & 0xffffu) > %uu) %s", ea_d(op).c_str(), 0x10000 - 4 * cnt, bail().c_str());
        E("  p += ea & 0xffffu;");
        for (uint32_t i = rd; i < 32; i++) E("  %s = ld32(p + %u);", w(i).c_str(), 4 * (i - rd));
        E("}");
        break;
    }
    case 47: {   // stmw
        uint32_t cnt = 32 - rd;
        E("{ u32 ea = %s; u8* p = wp[ea >> 16]; if (!p || (ea & 0xffffu) > %uu || codehit(cb, ea, %u)) %s", ea_d(op).c_str(),
          0x10000 - 4 * cnt, 4 * cnt, bail().c_str());
        E("  p += ea & 0xffffu;");
        for (uint32_t i = rd; i < 32; i++) E("  st32(p + %u, %s);", 4 * (i - rd), r(i).c_str());
        E("}");
        break;
    }
    case 48: fpcheck(); load(ea_d(op), 4, fw(rd) + " = fromf(%s);"); break;
    case 49: fpcheck(); load(ea_du(op), 4, fw(rd) + " = fromf(%s); " + w(ra) + " = ea;"); break;
    case 50: fpcheck(); load(ea_d(op), 8, fw(rd) + " = bitsd(%s);"); break;
    case 51: fpcheck(); load(ea_du(op), 8, fw(rd) + " = bitsd(%s); " + w(ra) + " = ea;"); break;
    case 52: fpcheck(); store(ea_d(op), 4, "tof(" + fr(rd) + ")"); break;
    case 53: fpcheck(); store(ea_du(op), 4, "tof(" + fr(rd) + ")", w(ra) + " = ea;"); break;
    case 54: fpcheck(); store(ea_d(op), 8, "dbits(" + fr(rd) + ")"); break;
    case 55: fpcheck(); store(ea_du(op), 8, "dbits(" + fr(rd) + ")", w(ra) + " = ea;"); break;
    case 59: fpcheck(); op59(op); break;
    case 63: fpcheck(); op63(op); break;
    default: E("#error untranslatable %08x", op); break;
    }
}

void Emitter::op19(uint32_t op) {
    const uint32_t rd = RD_(op), ra = RA_(op), rb = RB_(op);
    const uint32_t xo = (op >> 1) & 0x3ff;
    auto bit = [&](uint32_t b) { CR(); char s[48]; snprintf(s, sizeof s, "((cr >> %u) & 1u)", 31 - b); return std::string(s); };
    auto setbit = [&](const std::string& v) {
        CRW();
        E("cr = (cr & ~(1u << %u)) | (((%s) & 1u) << %u);", 31 - rd, v.c_str(), 31 - rd);
    };
    switch (xo) {
    case 0: {
        CRW();
        uint32_t shs = (7 - (ra >> 2)) * 4, shd = (7 - (rd >> 2)) * 4;
        E("cr = (cr & ~(15u << %u)) | (((cr >> %u) & 15u) << %u);", shd, shs, shd);
        break;
    }
    case 16: case 528: {
        uint32_t bo = rd, bi = ra;
        if (xo == 16 && !(bo & 4)) { ctr = ctr_w = true; E("ctr--;"); }
        std::string c = bcond(bo, bi, xo == 16);
        if (xo == 16) lr = true; else ctr = true;
        E("{ u32 t = %s & ~3u;", xo == 16 ? "lr" : "ctr");
        if (op & 1) { lr = lr_w = true; E("  lr = 0x%08xu;", pc() + 4); }
        if (c.empty()) E("  npc = t; }");
        else E("  npc = (%s) ? t : 0x%08xu; }", c.c_str(), pc() + 4);
        ended = true;
        break;
    }
    case 33: setbit("~(" + bit(ra) + " | " + bit(rb) + ")"); break;
    case 129: setbit(bit(ra) + " & ~" + bit(rb)); break;
    case 193: setbit(bit(ra) + " ^ " + bit(rb)); break;
    case 225: setbit("~(" + bit(ra) + " & " + bit(rb) + ")"); break;
    case 257: setbit(bit(ra) + " & " + bit(rb)); break;
    case 289: setbit("~(" + bit(ra) + " ^ " + bit(rb) + ")"); break;
    case 417: setbit(bit(ra) + " | ~" + bit(rb)); break;
    case 449: setbit(bit(ra) + " | " + bit(rb)); break;
    case 150: break;   // isync
    default: E("#error op19 %08x", op); break;
    }
}

void Emitter::op31(uint32_t op) {
    const uint32_t rd = RD_(op), ra = RA_(op), rb = RB_(op);
    const uint32_t xo = (op >> 1) & 0x3ff;
    const bool rc = op & 1;
    auto fin = [&](const char* expr) {   // r[RD] = d; Rc
        E("{ u32 d = %s; %s = d; }", expr, w(rd).c_str());
        if (rc) set_cr0(r(rd));
    };
    auto fina = [&](const std::string& expr) {   // r[RA] = d; Rc
        E("%s = %s;", w(ra).c_str(), expr.c_str());
        if (rc) set_cr0(r(ra));
    };
    std::string A = r(ra), B = r(rb), S = r(rd);   // (marks them used; harmless)
    switch (xo) {
    case 4: trap(rd, A, B); break;
    case 0: set_crf(rd >> 2, "(s32)" + A + " < (s32)" + B + " ? 8u : (s32)" + A + " > (s32)" + B + " ? 4u : 2u"); break;
    case 32: set_crf(rd >> 2, A + " < " + B + " ? 8u : " + A + " > " + B + " ? 4u : 2u"); break;
    case 8: case 520:
        E("{ u32 a = %s, b = %s, d = b - a; %s = (u32)(((u64)(~a) + b + 1) >> 32);", A.c_str(), B.c_str(), CAW());
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = (((a ^ b) & (b ^ d)) >> 31); so |= ov;"); }
        E("  %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 10: case 522:
        E("{ u32 a = %s, b = %s, d = a + b; %s = d < a;", A.c_str(), B.c_str(), CAW());
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = ((~(a ^ b) & (a ^ d)) >> 31); so |= ov;"); }
        E("  %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 11: fin(("(u32)(((u64)" + A + " * " + B + ") >> 32)").c_str()); break;
    case 75: fin(("(u32)((s64)(s32)" + A + " * (s32)" + B + " >> 32)").c_str()); break;
    case 19: E("%s = %s;", w(rd).c_str(), CR()); break;
    case 23: load(ea_x(op), 4, w(rd) + " = %s;"); break;
    case 55: load(ea_xu(op), 4, w(rd) + " = %s; " + w(ra) + " = ea;"); break;
    case 87: load(ea_x(op), 1, w(rd) + " = %s;"); break;
    case 119: load(ea_xu(op), 1, w(rd) + " = %s; " + w(ra) + " = ea;"); break;
    case 279: load(ea_x(op), 2, w(rd) + " = %s;"); break;
    case 311: load(ea_xu(op), 2, w(rd) + " = %s; " + w(ra) + " = ea;"); break;
    case 343: load(ea_x(op), 2, w(rd) + " = (u32)(s32)(s16)(%s);"); break;
    case 375: load(ea_xu(op), 2, w(rd) + " = (u32)(s32)(s16)(%s); " + w(ra) + " = ea;"); break;
    case 151: store(ea_x(op), 4, S); break;
    case 183: store(ea_xu(op), 4, S, w(ra) + " = ea;"); break;
    case 215: store(ea_x(op), 1, S); break;
    case 247: store(ea_xu(op), 1, S, w(ra) + " = ea;"); break;
    case 407: store(ea_x(op), 2, S); break;
    case 439: store(ea_xu(op), 2, S, w(ra) + " = ea;"); break;
    case 534: load(ea_x(op), 4, w(rd) + " = bs32(%s);"); break;
    case 790: load(ea_x(op), 2, w(rd) + " = bs16(%s);"); break;
    case 662: store(ea_x(op), 4, "bs32(" + S + ")"); break;
    case 918: store(ea_x(op), 2, "bs16(" + S + " & 0xffffu)"); break;
    case 24: E("{ u32 n = %s & 63u; %s = n > 31 ? 0u : %s << n; }", B.c_str(), w(ra).c_str(), S.c_str()); if (rc) set_cr0(r(ra)); break;
    case 536: E("{ u32 n = %s & 63u; %s = n > 31 ? 0u : %s >> n; }", B.c_str(), w(ra).c_str(), S.c_str()); if (rc) set_cr0(r(ra)); break;
    case 792:
        E("{ u32 n = %s & 63u; s32 v = (s32)%s; u32 d;", B.c_str(), S.c_str());
        E("  if (n > 31) { d = v < 0 ? 0xffffffffu : 0u; %s = v < 0; }", CAW());
        E("  else { d = (u32)(v >> n); ca = v < 0 && n && ((u32)v << (32u - n)) != 0; }");
        E("  %s = d; }", w(ra).c_str());
        if (rc) set_cr0(r(ra));
        break;
    case 824: {
        uint32_t n = rb;
        E("{ s32 v = (s32)%s; %s = (u32)(v >> %u); %s = %s; }", S.c_str(), w(ra).c_str(), n, CAW(),
          n ? ("v < 0 && ((u32)v << " + std::to_string(32 - n) + ") != 0").c_str() : "0");
        if (rc) set_cr0(r(ra));
        break;
    }
    case 26: fina("clz32(" + S + ")"); break;
    case 28: fina(S + " & " + B); break;
    case 60: fina(S + " & ~" + B); break;
    case 124: fina("~(" + S + " | " + B + ")"); break;
    case 284: fina("~(" + S + " ^ " + B + ")"); break;
    case 316: fina(S + " ^ " + B); break;
    case 412: fina(S + " | ~" + B); break;
    case 444: fina(S + " | " + B); break;
    case 476: fina("~(" + S + " & " + B + ")"); break;
    case 922: fina("(u32)(s32)(s16)" + S); break;
    case 954: fina("(u32)(s32)(s8)" + S); break;
    case 40: case 552:
        E("{ u32 a = %s, b = %s, d = b - a;", A.c_str(), B.c_str());
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = (((a ^ b) & (b ^ d)) >> 31); so |= ov;"); }
        E("  %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 104: case 616:
        E("{ u32 a = %s, d = 0u - a;", A.c_str());
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = a == 0x80000000u; so |= ov;"); }
        E("  %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 136: case 648: case 138: case 650: case 200: case 712: case 202: case 714:
    case 232: case 744: case 234: case 746: {
        const char* sum; const char* ovx;
        switch (xo & 0xff) {
        case 136: sum = "(u64)(~a) + b + ca"; ovx = "((a ^ b) & (b ^ d)) >> 31"; break;          // subfe
        case 138: sum = "(u64)a + b + ca"; ovx = "(~(a ^ b) & (a ^ d)) >> 31"; break;            // adde
        case 200: sum = "(u64)(~a) + ca"; ovx = "(a & d) >> 31"; break;                          // subfze
        case 202: sum = "(u64)a + ca"; ovx = "(~a & d) >> 31"; break;                            // addze
        case 232: sum = "(u64)(~a) + 0xffffffffull + ca"; ovx = "(~a & (~a ^ d)) >> 31"; break;  // subfme
        default: sum = "(u64)a + 0xffffffffull + ca"; ovx = "(a & ~d) >> 31"; break;             // addme
        }
        CAW();
        E("{ u32 a = %s, b = %s; u64 t = %s; u32 d = (u32)t; ca = (u32)(t >> 32); (void)b;", A.c_str(), B.c_str(), sum);
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = %s; so |= ov;", ovx); }
        E("  %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    }
    case 235: case 747:
        E("{ s64 p = (s64)(s32)%s * (s32)%s; u32 d = (u32)p;", A.c_str(), B.c_str());
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = p != (s64)(s32)d; so |= ov;"); }
        E("  %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 266: case 778:
        E("{ u32 a = %s, b = %s, d = a + b;", A.c_str(), B.c_str());
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = (~(a ^ b) & (a ^ d)) >> 31; so |= ov;"); }
        E("  %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 459: case 971:
        E("{ u32 a = %s, b = %s, d, o; if (b == 0) { d = 0; o = 1; } else { d = a / b; o = 0; }", A.c_str(), B.c_str());
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = o; so |= ov;"); }
        E("  (void)o; %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 491: case 1003:
        E("{ s32 a = (s32)%s, b = (s32)%s; u32 d, o;", A.c_str(), B.c_str());
        E("  if (b == 0 || (a == (s32)0x80000000u && b == -1)) { d = (a < 0 && b == 0) ? 0xffffffffu : (b == 0 ? 0u : 0x80000000u); o = 1; }");
        E("  else { d = (u32)(a / b); o = 0; }");
        if (op & 0x400) { ov = ov_w = so = so_w = true; E("  ov = o; so |= ov;"); }
        E("  (void)o; %s = d; }", w(rd).c_str());
        if (rc) set_cr0(r(rd));
        break;
    case 83: E("%s = S32(O_MSR);", w(rd).c_str()); break;
    case 144: {
        uint32_t crm = (op >> 12) & 0xff, m = 0;
        for (int i = 0; i < 8; i++) if (crm & (0x80 >> i)) m |= 0xf0000000u >> (i * 4);
        CRW();
        E("cr = (cr & %s) | (%s & %s);", hex(~m).c_str(), S.c_str(), hex(m).c_str());
        break;
    }
    case 512: {
        uint32_t sh = (7 - (rd >> 2)) * 4;
        CRW(); so = so_w = ov = ov_w = ca = ca_w = true;
        E("cr = (cr & ~(15u << %u)) | (((so << 3) | (ov << 2) | (ca << 1)) << %u); so = ov = ca = 0;", sh, sh);
        break;
    }
    case 339: {
        uint32_t spr = spr_of(op);
        std::string d = w(rd);
        switch (spr) {
        case 1: so = ov = ca = bc = true; E("%s = (so << 31) | (ov << 30) | (ca << 29) | bc;", d.c_str()); break;
        case 8: lr = true; E("%s = lr;", d.c_str()); break;
        case 9: ctr = true; E("%s = ctr;", d.c_str()); break;
        case 18: E("%s = S32(O_DSISR);", d.c_str()); break;
        case 19: E("%s = S32(O_DAR);", d.c_str()); break;
        case 22: E("%s = S32(O_DEC) - (u32)%s;", d.c_str(), ticks().c_str()); break;
        case 25: E("%s = S32(O_SDR1);", d.c_str()); break;
        case 26: E("%s = S32(O_SRR0);", d.c_str()); break;
        case 27: E("%s = S32(O_SRR1);", d.c_str()); break;
        case 268: E("%s = (u32)(S64(O_TB) + %s);", d.c_str(), ticks().c_str()); break;
        case 269: E("%s = (u32)((S64(O_TB) + %s) >> 32);", d.c_str(), ticks().c_str()); break;
        case 272: case 273: case 274: case 275: E("%s = S32(O_SPRG + %u);", d.c_str(), 4 * (spr - 272)); break;
        case 282: E("%s = S32(O_EAR);", d.c_str()); break;
        case 287: E("%s = S32(O_PVR);", d.c_str()); break;
        case 1008: E("%s = S32(O_HID0);", d.c_str()); break;
        case 1009: E("%s = S32(O_HID1);", d.c_str()); break;
        case 1010: E("%s = S32(O_IABR);", d.c_str()); break;
        default: E("#error mfspr %u", spr); break;
        }
        break;
    }
    case 467: {
        uint32_t spr = spr_of(op);
        switch (spr) {
        case 1: so = so_w = ov = ov_w = ca = ca_w = bc = bc_w = true;
            E("{ u32 v = %s; so = v >> 31 & 1u; ov = v >> 30 & 1u; ca = v >> 29 & 1u; bc = v & 0x7fu; }", S.c_str()); break;
        case 8: lr = lr_w = true; E("lr = %s;", S.c_str()); break;
        case 9: ctr = ctr_w = true; E("ctr = %s;", S.c_str()); break;
        case 18: E("S32(O_DSISR) = %s;", S.c_str()); break;
        case 19: E("S32(O_DAR) = %s;", S.c_str()); break;
        case 26: E("S32(O_SRR0) = %s;", S.c_str()); break;
        case 27: E("S32(O_SRR1) = %s;", S.c_str()); break;
        case 272: case 273: case 274: case 275: E("S32(O_SPRG + %u) = %s;", 4 * (spr - 272), S.c_str()); break;
        case 1008: E("S32(O_HID0) = %s;", S.c_str()); break;
        case 1009: E("S32(O_HID1) = %s;", S.c_str()); break;
        default: E("#error mtspr %u", spr); break;
        }
        break;
    }
    case 371: {
        uint32_t tbr = spr_of(op);
        if (tbr == 269) E("%s = (u32)((S64(O_TB) + %s) >> 32);", w(rd).c_str(), ticks().c_str());
        else E("%s = (u32)(S64(O_TB) + %s);", w(rd).c_str(), ticks().c_str());
        break;
    }
    case 595: E("%s = S32(O_SR + %u);", w(rd).c_str(), 4 * ((op >> 16) & 15)); break;
    case 659: E("%s = S32(O_SR + 4 * (%s >> 28));", w(rd).c_str(), B.c_str()); break;
    case 54: case 86: case 246: case 278: case 470: case 982:
    case 306: case 370: case 566: case 598: case 854: case 978: case 1010:
        break;
    case 1014: {   // dcbz: 32 bytes, aligned (one page, one code line)
        E("{ u32 ea = (%s) & ~31u; u8* p = wp[ea >> 16]; if (!p || codehit(cb, ea, 32)) %s", ea_x(op).c_str(), bail().c_str());
        E("  p += ea & 0xffffu; *(u64*)p = 0; *(u64*)(p + 8) = 0; *(u64*)(p + 16) = 0; *(u64*)(p + 24) = 0; }");
        break;
    }
    case 535: case 567: case 599: case 631: case 663: case 695: case 727: case 759: case 983: {
        fpcheck();
        bool upd = xo == 567 || xo == 631 || xo == 695 || xo == 759;
        std::string ea = upd ? ea_xu(op) : ea_x(op);
        std::string u = upd ? " " + w(ra) + " = ea;" : "";
        switch (xo) {
        case 535: case 567: load(ea, 4, fw(rd) + " = fromf(%s);" + u); break;
        case 599: case 631: load(ea, 8, fw(rd) + " = bitsd(%s);" + u); break;
        case 663: case 695: store(ea, 4, "tof(" + fr(rd) + ")", upd ? w(ra) + " = ea;" : std::string()); break;
        case 727: case 759: store(ea, 8, "dbits(" + fr(rd) + ")", upd ? w(ra) + " = ea;" : std::string()); break;
        case 983: store(ea, 4, "(u32)dbits(" + fr(rd) + ")"); break;
        }
        break;
    }
    default: E("#error op31 %08x", op); break;
    }
}

void Emitter::op59(uint32_t op) {
    const uint32_t rd = RD_(op), ra = RA_(op), rb = RB_(op), rc = RC_(op);
    std::string a = fr(ra), b = fr(rb), c = fr(rc), d;
    switch ((op >> 1) & 31) {
    case 18: d = "rs(" + a + " / " + b + ")"; break;
    case 20: d = "rs(" + a + " - " + b + ")"; break;
    case 21: d = "rs(" + a + " + " + b + ")"; break;
    case 22: d = "rs(sqrt(" + b + "))"; break;
    case 24: d = "rs(K1 / " + b + ")"; break;
    case 25: d = "rs(" + a + " * " + c + ")"; break;
    case 28: d = "rs(" + a + " * " + c + " - " + b + ")"; break;
    case 29: d = "rs(" + a + " * " + c + " + " + b + ")"; break;
    case 30: d = "rs(-(" + a + " * " + c + " - " + b + "))"; break;
    case 31: d = "rs(-(" + a + " * " + c + " + " + b + "))"; break;
    default: E("#error op59 %08x", op); return;
    }
    E("%s = %s;", fw(rd).c_str(), d.c_str());
    fpres(fr(rd));
    if (op & 1) set_cr1();
}

void Emitter::op63(uint32_t op) {
    const uint32_t rd = RD_(op), ra = RA_(op), rb = RB_(op), rc = RC_(op);
    const uint32_t xo5 = (op >> 1) & 31;
    if (xo5 >= 18 && xo5 != 24 && xo5 != 27 && xo5 != 19) {
        std::string a = fr(ra), b = fr(rb), c = fr(rc), d;
        switch (xo5) {
        case 18: d = a + " / " + b; break;
        case 20: d = a + " - " + b; break;
        case 21: d = a + " + " + b; break;
        case 22: d = "sqrt(" + b + ")"; break;
        case 23:   // fsel: no flags
            E("%s = (%s >= K0) ? %s : %s;", fw(rd).c_str(), a.c_str(), c.c_str(), b.c_str());
            if (op & 1) set_cr1();
            return;
        case 25: d = a + " * " + c; break;
        case 26: d = "K1 / sqrt(" + b + ")"; break;
        case 28: d = a + " * " + c + " - " + b; break;
        case 29: d = a + " * " + c + " + " + b; break;
        case 30: d = "-(" + a + " * " + c + " - " + b + ")"; break;
        case 31: d = "-(" + a + " * " + c + " + " + b + ")"; break;
        default: E("#error op63 %08x", op); return;
        }
        E("%s = %s;", fw(rd).c_str(), d.c_str());
        fpres(fr(rd));
        if (op & 1) set_cr1();
        return;
    }
    const uint32_t xo = (op >> 1) & 0x3ff;
    switch (xo) {
    case 0: case 32: {
        uint32_t sh = (7 - (rd >> 2)) * 4;
        flush_fl();
        CRW(); FPSCRW();
        E("{ double a = %s, b = %s; u32 c = (a != a || b != b) ? 1u : a < b ? 8u : a > b ? 4u : 2u;", fr(ra).c_str(), fr(rb).c_str());
        E("  cr = (cr & ~(15u << %u)) | (c << %u); fpscr = (fpscr & ~(15u << 12)) | (c << 12); }", sh, sh);
        return;
    }
    case 12: E("%s = rs(%s);", fw(rd).c_str(), fr(rb).c_str()); fpres(fr(rd)); break;
    case 14:
        flush_fl();   // reads RN
        E("%s = bitsd(0xfff8000000000000ull | c->fctiw_fn(%s, %s & 3u));", fw(rd).c_str(), fr(rb).c_str(), FPSCR());
        break;
    case 15:
        E("{ double b = %s; s32 v; if (b != b) v = (s32)0x80000000u; else if (b >= K2P31) v = 0x7fffffff;", fr(rb).c_str());
        E("  else if (b <= KM2P31M1) v = (s32)0x80000000u; else v = (s32)(s64)b; %s = bitsd(0xfff8000000000000ull | (u32)v); }",
          fw(rd).c_str());
        break;
    case 38: flush_fl(); E("fpscr |= %s;", hex(0x80000000u >> rd).c_str()); FPSCRW(); break;
    case 70: flush_fl(); E("fpscr &= %s;", hex(~(0x80000000u >> rd)).c_str()); FPSCRW(); break;
    case 40: E("%s = bitsd(dbits(%s) ^ 0x8000000000000000ull);", fw(rd).c_str(), fr(rb).c_str()); break;
    case 72: E("%s = %s;", fw(rd).c_str(), fr(rb).c_str()); break;
    case 136: E("%s = bitsd(dbits(%s) | 0x8000000000000000ull);", fw(rd).c_str(), fr(rb).c_str()); break;
    case 264: E("%s = bitsd(dbits(%s) & 0x7fffffffffffffffull);", fw(rd).c_str(), fr(rb).c_str()); break;
    case 64: {
        uint32_t shs = (7 - (ra >> 2)) * 4, shd = (7 - (rd >> 2)) * 4;
        flush_fl();
        CRW(); FPSCRW();
        E("cr = (cr & ~(15u << %u)) | (((fpscr >> %u) & 15u) << %u); fpscr &= %s;", shd, shs, shd,
          hex(~((15u << shs) & 0x9ff80700u)).c_str());
        return;
    }
    case 134: {
        uint32_t sh = (7 - (rd >> 2)) * 4;
        flush_fl();
        FPSCRW();
        E("fpscr = (fpscr & ~(15u << %u)) | (%uu << %u);", sh, (op >> 12) & 15, sh);
        break;
    }
    case 583: flush_fl(); E("%s = bitsd(0xfff8000000000000ull | %s);", fw(rd).c_str(), FPSCR()); break;
    case 711: {
        uint32_t fm = (op >> 17) & 0xff, m = 0;
        for (int i = 0; i < 8; i++) if (fm & (0x80 >> i)) m |= 0xf0000000u >> (i * 4);
        flush_fl();
        FPSCRW();
        E("fpscr = (fpscr & %s) | ((u32)dbits(%s) & %s);", hex(~m).c_str(), fr(rb).c_str(), hex(m).c_str());
        break;
    }
    default: E("#error op63 %08x", op); return;
    }
    if (op & 1) set_cr1();
}

} // namespace

const void* helper_table() { return &hp_table; }

void emit_block(std::string& out, const char* name, uint32_t pc, const uint32_t* ops, int n, const Layout& L, bool indirect) {
    if (indirect)
        for (const char* h : hp_names) { out += "#define "; out += h; out += " c->h->"; out += h; out += "\n"; }
    Emitter e(L, pc);
    for (int i = 0; i < n; i++) {
        e.idx = i;
        char c[48];
        snprintf(c, sizeof c, "/* %08x: %08x */", pc + 4u * uint32_t(i), ops[i]);
        e.body += "  ";
        e.body += c;
        e.body += "\n";
        e.insn(ops[i]);
    }
    if (!e.ended) e.E("npc = 0x%08xu;", pc + 4u * uint32_t(n));
    e.idx = n;
    if (e.fl_pending) e.flush_fl();
    e.E("n = %d;", n);

    char b[256];
    snprintf(b, sizeof b, "u32 %s(struct ctx* c) {\n  u8* st = c->st; u8** rp = c->rp; u8** wp = c->wp; const u8* cb = c->cb; u32 tbf = c->tbf;\n"
             "  u32 n, npc; double fl = 0;\n", name);
    out += b;
    for (int i = 0; i < 32; i++) if (e.gpr_used >> i & 1) { snprintf(b, sizeof b, "  u32 r%d = S32(O_R + %d);\n", i, 4 * i); out += b; }
    for (int i = 0; i < 32; i++) if (e.fpr_used >> i & 1) { snprintf(b, sizeof b, "  double f%d = SD(O_F + %d);\n", i, 8 * i); out += b; }
    if (e.cr) out += "  u32 cr = S32(O_CR);\n";
    if (e.so) out += "  u32 so = S32(O_SO);\n";
    if (e.ov) out += "  u32 ov = S32(O_OV);\n";
    if (e.ca) out += "  u32 ca = S32(O_CA);\n";
    if (e.bc) out += "  u32 bc = S32(O_BC);\n";
    if (e.lr) out += "  u32 lr = S32(O_LR);\n";
    if (e.ctr) out += "  u32 ctr = S32(O_CTR);\n";
    if (e.fpscr) out += "  u32 fpscr = S32(O_FPSCR);\n";
    out += "  (void)rp; (void)wp; (void)cb; (void)tbf; (void)fl;\n";
    out += e.body;
    out += "out:\n";
    for (int i = 0; i < 32; i++) if (e.gpr_wr >> i & 1) { snprintf(b, sizeof b, "  S32(O_R + %d) = r%d;\n", 4 * i, i); out += b; }
    for (int i = 0; i < 32; i++) if (e.fpr_wr >> i & 1) { snprintf(b, sizeof b, "  SD(O_F + %d) = f%d;\n", 8 * i, i); out += b; }
    if (e.cr_w) out += "  S32(O_CR) = cr;\n";
    if (e.so_w) out += "  S32(O_SO) = so;\n";
    if (e.ov_w) out += "  S32(O_OV) = ov;\n";
    if (e.ca_w) out += "  S32(O_CA) = ca;\n";
    if (e.bc_w) out += "  S32(O_BC) = bc;\n";
    if (e.lr_w) out += "  S32(O_LR) = lr;\n";
    if (e.ctr_w) out += "  S32(O_CTR) = ctr;\n";
    if (e.fpscr_w) out += "  S32(O_FPSCR) = fpscr;\n";
    out += "  S32(O_PC) = npc;\n  return n;\n}\n";
    if (indirect)
        for (const char* h : hp_names) { out += "#undef "; out += h; out += "\n"; }
}

} // namespace rec
