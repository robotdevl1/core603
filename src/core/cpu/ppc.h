// PowerPC 603e interpreter (our own code; behaviour from the PowerPC
// architecture and the 603e user's manual). Big-endian, 32-bit.
// Address translation is not modelled: the program runs with effective =
// physical addresses (Model 3 games map 1:1 with BATs; checked in the trace).
#pragma once
#include <cstdint>
#include <vector>
#include <unordered_map>
#include <cstdlib>
#include <cstring>

namespace ppc {

// The memory the CPU sees. Fast pages (64 KB) point straight at host memory
// holding big-endian bytes; the rest goes to the slow handlers.
struct Bus {
    static constexpr int PAGE_BITS = 16;
    static constexpr uint32_t PAGE_MASK = (1u << PAGE_BITS) - 1;
    uint8_t* rpage[1u << (32 - PAGE_BITS)] = {};
    uint8_t* wpage[1u << (32 - PAGE_BITS)] = {};
    // reads that went to devices (the poll-loop skip needs reads without
    // side effects; a board takes back its pure status reads with io_reads--)
    uint64_t io_reads = 0;

    virtual ~Bus() = default;
    virtual uint8_t  io_r8(uint32_t a) = 0;
    virtual uint16_t io_r16(uint32_t a) = 0;
    virtual uint32_t io_r32(uint32_t a) = 0;
    virtual uint64_t io_r64(uint32_t a) = 0;
    virtual void io_w8(uint32_t a, uint8_t v) = 0;
    virtual void io_w16(uint32_t a, uint16_t v) = 0;
    virtual void io_w32(uint32_t a, uint32_t v) = 0;
    virtual void io_w64(uint32_t a, uint64_t v) = 0;

    void map(uint32_t start, uint32_t size, uint8_t* host, bool writable) {
        for (uint32_t off = 0; off < size; off += 1u << PAGE_BITS) {
            rpage[(start + off) >> PAGE_BITS] = host + off;
            wpage[(start + off) >> PAGE_BITS] = writable ? host + off : nullptr;
        }
    }
    // read only (a ROM mapped from its file, plat::RomFile: its pages may not be written;
    // rpage is never written through)
    void map(uint32_t start, uint32_t size, const uint8_t* host, bool writable) {
        if (writable) abort();
        map(start, size, const_cast<uint8_t*>(host), false);
    }
    void unmap(uint32_t start, uint32_t size) {
        for (uint32_t off = 0; off < size; off += 1u << PAGE_BITS) {
            rpage[(start + off) >> PAGE_BITS] = nullptr;
            wpage[(start + off) >> PAGE_BITS] = nullptr;
        }
    }

    inline uint8_t r8(uint32_t a) {
        if (uint8_t* p = rpage[a >> PAGE_BITS]) return p[a & PAGE_MASK];
        io_reads++;
        return io_r8(a);
    }
    inline uint16_t r16(uint32_t a) {
        uint8_t* p = rpage[a >> PAGE_BITS];
        if (p && (a & PAGE_MASK) <= PAGE_MASK - 1) { p += a & PAGE_MASK; return uint16_t(p[0] << 8 | p[1]); }
        if (p) return uint16_t(r8(a) << 8 | r8(a + 1));
        io_reads++;
        return io_r16(a);
    }
    inline uint32_t r32(uint32_t a) {
        uint8_t* p = rpage[a >> PAGE_BITS];
        if (p && (a & PAGE_MASK) <= PAGE_MASK - 3) { uint32_t v; memcpy(&v, p + (a & PAGE_MASK), 4); return __builtin_bswap32(v); }
        if (p) return uint32_t(r16(a)) << 16 | r16(a + 2);
        io_reads++;
        return io_r32(a);
    }
    inline uint64_t r64(uint32_t a) {
        uint8_t* p = rpage[a >> PAGE_BITS];
        if (p && (a & PAGE_MASK) <= PAGE_MASK - 7) { uint64_t v; memcpy(&v, p + (a & PAGE_MASK), 8); return __builtin_bswap64(v); }
        if (p) return uint64_t(r32(a)) << 32 | r32(a + 4);
        io_reads++;
        return io_r64(a);
    }
    inline void w8(uint32_t a, uint8_t v) {
        if (uint8_t* p = wpage[a >> PAGE_BITS]) { p[a & PAGE_MASK] = v; return; }
        io_w8(a, v);
    }
    inline void w16(uint32_t a, uint16_t v) {
        uint8_t* p = wpage[a >> PAGE_BITS];
        if (p && (a & PAGE_MASK) <= PAGE_MASK - 1) { p += a & PAGE_MASK; p[0] = v >> 8; p[1] = uint8_t(v); return; }
        if (p) { w8(a, v >> 8); w8(a + 1, uint8_t(v)); return; }
        io_w16(a, v);
    }
    inline void w32(uint32_t a, uint32_t v) {
        uint8_t* p = wpage[a >> PAGE_BITS];
        if (p && (a & PAGE_MASK) <= PAGE_MASK - 3) { v = __builtin_bswap32(v); memcpy(p + (a & PAGE_MASK), &v, 4); return; }
        if (p) { w16(a, v >> 16); w16(a + 2, uint16_t(v)); return; }
        io_w32(a, v);
    }
    inline void w64(uint32_t a, uint64_t v) {
        uint8_t* p = wpage[a >> PAGE_BITS];
        if (p && (a & PAGE_MASK) <= PAGE_MASK - 7) { v = __builtin_bswap64(v); memcpy(p + (a & PAGE_MASK), &v, 8); return; }
        if (p) { w32(a, uint32_t(v >> 32)); w32(a + 4, uint32_t(v)); return; }
        io_w64(a, v);
    }
};

// MSR bits
enum : uint32_t {
    MSR_POW = 1u << 18, MSR_ILE = 1u << 16, MSR_EE = 1u << 15, MSR_PR = 1u << 14,
    MSR_FP = 1u << 13, MSR_ME = 1u << 12, MSR_FE0 = 1u << 11, MSR_SE = 1u << 10,
    MSR_BE = 1u << 9, MSR_FE1 = 1u << 8, MSR_IP = 1u << 6, MSR_IR = 1u << 5,
    MSR_DR = 1u << 4, MSR_RI = 1u << 1, MSR_LE = 1u << 0,
};

struct State {
    uint32_t r[32];
    double f[32];
    uint32_t pc, lr, ctr, cr, msr, fpscr;
    uint32_t xer_so, xer_ov, xer_ca, xer_bc; // XER split: SO, OV, CA (0/1), byte count
    uint32_t srr0, srr1, sprg[4], dar, dsisr, dec, sdr1, ear;
    uint64_t tb;
    uint32_t hid0, hid1, hid2, iabr, pvr;
    uint32_t ibat[8], dbat[8], sr[16];
    uint32_t dmiss, dcmp, hash1, hash2, imiss, icmp, rpa;
    uint32_t reserve, reserve_addr;
};

// Translated code (src/recomp): one entry per instruction word of the
// pages that may hold code; a block starting there, when one is ready.
class Cpu;
// (the same layout as `struct ctx` in ppc_emit.cpp's prelude)
struct NativeCtx {
    uint8_t* st; uint8_t** rp; uint8_t** wp; const uint8_t* cb; uint32_t tbf;
    Cpu* cpu;
    // device accesses (size, index in the block, pc); null: the block stops before them
    uint64_t (*rd)(NativeCtx*, uint32_t ea, uint32_t size, uint32_t idx, uint32_t pc);
    void (*wr)(NativeCtx*, uint32_t ea, uint64_t v, uint32_t size, uint32_t idx, uint32_t pc);
    uint32_t synced;   // instructions already ticked by rd / wr
    uint32_t io;       // the block left after a device access
    // what translated code calls and the float constants it reads, here
    // rather than as imports or data items: no address outside the code is
    // baked into it, so it can be kept between starts (TECHNICAL 8 "The kept code")
    double (*sqrt_fn)(double);
    uint32_t (*fctiw_fn)(double, uint32_t);
    double (*nan_fn)(uint32_t, double, double, double);   // ppc_nan: a NaN result as the PowerPC makes it
    double k[4] = {0.0, 1.0, 2147483648.0, -2147483649.0};
};
// a float operation's NaN result as the PowerPC makes it (xo5: the A-form opcode; ppc.cpp)
double ppc_nan(uint32_t xo5, double a, double b, double c);
struct NativeEntry {
    uint32_t (*fn)(NativeCtx*) = nullptr;   // runs k instructions, returns k (ppc_emit.h)
    uint16_t len = 0;
    uint8_t state = 0;                       // NE_*
    uint8_t last_bc = 0;                     // the block ends in a bc (the poll-loop skip looks at it)
    uint32_t count = 0;                      // runs by the interpreter at a block start
    uint32_t serial = 0;                     // the request it waits for
};
enum : uint8_t { NE_NONE = 0, NE_QUEUED = 1, NE_READY = 2, NE_NEVER = 3 };
class Cpu;
class NativeCode {
public:
    virtual ~NativeCode() = default;
    virtual void note(uint32_t pc, NativeEntry& e) = 0;              // a hot block start
    virtual void poll() = 0;                                          // install finished blocks
    virtual void code_written(uint32_t ea, uint32_t len) = 0;         // a store hit a code line
    virtual uint32_t run_checked(Cpu& c, NativeEntry& e, uint32_t pc) = 0;   // M3_JIT_CHECK
};

class Cpu {
public:
    State s{};
    Bus* bus = nullptr;
    bool irq_line = false;        // external interrupt input (level)
    uint64_t cycles = 0;          // instructions run (1 per instruction)
    uint32_t tb_divider = 4;      // time base / DEC tick every N cycles (bus/4)
    uint32_t tb_frac = 0;
    bool dec_pending = false;
    uint64_t wake_at = 0;         // a board event the CPU may be polling for (e.g. DMA done), in cycles
    uint64_t poll_skipped = 0;    // cycles skipped in poll loops (statistics)
    std::vector<uint32_t>* insn_samples = nullptr;   // debug: the PC every 1009 instructions run
    uint32_t insn_sample_left = 1009;
    // optional trace hook: called before each instruction
    void (*trace)(Cpu&, uint32_t pc, uint32_t op, void* user) = nullptr;
    void* trace_user = nullptr;
    // unknown-instruction report (pc, op); default prints once
    uint32_t unknown_count = 0;

    // translated code (null: the interpreter alone)
    NativeCode* native = nullptr;
    NativeEntry* ntab[1u << 16] = {};          // by 64 KB page
    const uint8_t* code_bits = nullptr;        // RAM 64-byte lines holding translated code
    bool native_checking = false;
    uint32_t native_hot = 8;                   // interpreter runs before a block is asked for
    uint64_t native_insns = 0;                 // instructions run by translated code (statistics)
    uint64_t native_calls = 0;                 // translated functions entered
    uint64_t native_links = 0;                 // of them, entered straight after another (block linking)
    uint64_t native_io = 0;                    // device accesses made by translated code
    uint64_t interp_forced = 0, interp_never = 0, interp_cold = 0, interp_budget = 0;   // and why others were not
    NativeCtx nctx{};
    // one instruction by the interpreter, no skips or exceptions (checks)
    void step_one() { uint32_t pc = s.pc, op = bus->r32(pc); s.pc = pc + 4; step(op); tick(1); }

    void reset();
    // run until `cycles` >= target (or a stop request)
    void run(uint64_t target);
    bool stop = false;

    uint32_t get_xer() const {
        return (s.xer_so << 31) | (s.xer_ov << 30) | (s.xer_ca << 29) | s.xer_bc;
    }
    void set_xer(uint32_t v) {
        s.xer_so = v >> 31 & 1; s.xer_ov = v >> 30 & 1; s.xer_ca = v >> 29 & 1; s.xer_bc = v & 0x7f;
    }

private:
    void exception(uint32_t vector, uint32_t srr1_bits, uint32_t return_pc);
    void step(uint32_t op);
    void op19(uint32_t op);
    void op31(uint32_t op);
    void op59(uint32_t op);
    void op63(uint32_t op);
    uint32_t mfspr(uint32_t spr);
    void mtspr(uint32_t spr, uint32_t v);
    void unknown(uint32_t op);
public:
    void tick(uint32_t n);
private:
    // stores by the interpreter: a line holding translated code is told
    inline void code_check(uint32_t a, uint32_t len) {
        if (!code_bits || a >= 0x800000u) return;
        for (uint32_t l = a >> 6, e = (a + len - 1) >> 6; l <= e; l++)
            if (code_bits[l >> 3] >> (l & 7) & 1) { native->code_written(a, len); return; }
    }
    inline void st8(uint32_t a, uint8_t v) { bus->w8(a, v); code_check(a, 1); }
    inline void st16(uint32_t a, uint16_t v) { bus->w16(a, v); code_check(a, 2); }
    inline void st32(uint32_t a, uint32_t v) { bus->w32(a, v); code_check(a, 4); }
    inline void st64(uint32_t a, uint64_t v) { bus->w64(a, v); code_check(a, 8); }
    uint32_t skip_delay_loop(uint32_t pc, uint32_t op, uint64_t target);
    bool skip_poll_loop(uint32_t branch_pc, uint64_t target);
    enum : uint8_t { POLL_NO = 0, POLL_PURE = 1, POLL_FIXED = 2 };   // poll_loop_pure's verdicts
    uint8_t poll_loop_pure(uint32_t head, uint32_t branch_pc);
    bool fixed_point(uint32_t head, uint32_t branch_pc);
    bool exits_after(uint32_t head, uint32_t branch_pc, uint64_t turns);
    // the poll-loop skip: the last short backward branch taken and when
    uint32_t poll_branch = 0;
    uint64_t poll_cycles = 0, poll_io = 0;
    std::unordered_map<uint32_t, uint8_t> poll_verdict;   // loop head -> POLL_*
    uint32_t last_verdict_head = ~0u;                  // the last one looked up
    uint8_t last_verdict = POLL_NO;
    bool skip_loops = getenv("M3_NO_LOOP_SKIP") == nullptr; // the delay-loop fast path (on)
    bool skip_polls = getenv("M3_NO_POLL_SKIP") == nullptr; // the poll-loop fast path (on)
    inline void set_cr0(uint32_t v) {
        uint32_t c = (int32_t)v < 0 ? 8 : (v ? 4 : 2);
        s.cr = (s.cr & 0x0fffffff) | ((c | s.xer_so) << 28);
    }
    void set_cr1() { s.cr = (s.cr & 0xf0ffffff) | ((s.fpscr >> 28) << 24); }
    void fp_result_flags(double d);
    uint32_t next_pc = 0;
};

} // namespace ppc
