// PowerPC -> C translation of one basic block (our own code). The C is
// compiled on the player's machine (MIR, src/recomp/jit.cpp) or, for
// developers, by GCC. TECHNICAL.md 8.
//
// The contract with the interpreter (src/cpu/ppc.cpp), which makes the
// translated code exact:
// - a block is straight-line code from its entry, ending after its first
//   branch, or before an instruction it does not translate;
// - its function runs instructions 0..k-1 and returns k. k == len: all ran
//   (the last may be a branch; the PC is set). k < len: it stopped before
//   instruction k, which has done nothing; the interpreter runs it (device
//   accesses, stores into code, FP unavailable). The PC is set to it;
// - the time base and DEC are not moved: the caller ticks k instructions.
//   Reads of them inside the block add the instructions run so far;
// - the caller runs a block only when its whole length fits before the
//   slice's end and before DEC can pass zero with interrupts on.
#pragma once
#include <cstdint>
#include <string>

namespace rec {

constexpr int MAX_BLOCK = 64;           // instructions

// offsets into ppc::State, and the board's timer divider, for the C prelude
struct Layout {
    uint32_t r, f, pc, lr, ctr, cr, msr, fpscr, xer_so, xer_ov, xer_ca, xer_bc;
    uint32_t srr0, srr1, sprg, dar, dsisr, dec, sdr1, ear, tb, hid0, hid1, iabr, pvr, sr;
    uint32_t tb_divider;
};
Layout layout_of_cpu(uint32_t tb_divider);

// can the translator do this instruction? (pc: its address, next: the word after)
bool translatable(uint32_t op, uint32_t next);
// is it a branch (ends a block)?
bool is_branch(uint32_t op);

// types, the state's offsets and helpers: once per C module
std::string prelude(const Layout& L);
// one block as `uint32_t NAME(struct ctx* c)`; indirect: the prelude's
// helpers called through the context's table (helper_table) instead of
// left for MIR to inline: MIR stops inlining once a block has grown past its
// limit, and a call it leaves puts the helper's address in the code, which
// then could not be kept between starts (TECHNICAL 8 "The kept code")
void emit_block(std::string& out, const char* name, uint32_t pc, const uint32_t* ops, int n, const Layout& L,
                bool indirect = false);
// the prelude's helpers, compiled here (the same results), in the order of
// the prelude's `struct hp`; the context points at it
const void* helper_table();

} // namespace rec
