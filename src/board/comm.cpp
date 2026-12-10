// The Model 3 communication board, host side (see comm.h).
#include "comm.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace m3 {

namespace {
inline uint16_t swap16(uint16_t v) { return uint16_t(v << 8 | v >> 8); }
}

void CommBoard::reset() {
    commbank = 0;
    status0 = status1 = 0;
    recv_offset = recv_size = send_offset = send_size = 0;
    cpu_reset = true;
    irq2 = false;
    link_state = 0;
    log_on = getenv("M3_LOG_COMM") != nullptr;
    if (getenv("M3_LINK_SIM")) link = true;   // study: the simulated board without a network
}

void CommBoard::log_reg(const char* what, int reg, uint16_t v) {
    unsigned long long f = log_frame ? *log_frame : 0;
    unsigned pc = log_pc ? *log_pc : 0;
    if (what[0] == 'r') {                 // polls: only a new value or a new pc
        uint32_t key = uint32_t(v) << 16 ^ (pc & 0xffff);
        if (rd_last[reg / 2 & 0x7f] == key) return;
        rd_last[reg / 2 & 0x7f] = key;
    }
    fprintf(stderr, "comm %s reg %02x = %04x frame %llu pc %08x\n", what, reg, v, f, pc);
    if (what[0] == 'w' && reg == 0xc0 && v) {
        fprintf(stderr, "comm 68000 RAM 0x3e0-0x43f:");
        for (int i = 0x3e0; i < 0x440; i += 2) fprintf(stderr, "%s%04x", (i & 15) ? " " : "\n  ", m68k_ram[i / 2]);
        fprintf(stderr, "\n");
    }
}

void CommBoard::log_ram(bool w, uint32_t a) {
    uint32_t pc = log_pc ? *log_pc : 0;
    uint64_t key = uint64_t(pc) << 32 | uint64_t(w) << 31 | (a >> 8);
    for (uint64_t k : ram_seen) if (k == key) return;
    if (ram_seen.size() > 4000 || (pc >= 0x12ee4 && pc < 0x12f50) || (pc >= 0xc130 && pc < 0xc160)) return;   // not the RAM tests (PE, Scud)
    ram_seen.push_back(key);
    fprintf(stderr, "comm ram %s +%04x pc %08x frame %llu bank %u\n", w ? "w" : "r", a, pc,
            (unsigned long long)(log_frame ? *log_frame : 0), commbank & 1);
}

// Once per video frame: the board's 68000's part, done directly (TECHNICAL
// 2d, 13). State 2 = this cabinet sent init (cmd 7); when every cabinet has,
// all report phase 1 (linked) in the same frame. Linked: our block goes out,
// the others' are written into comm RAM, and the frame counter (+4) ticks.
void CommBoard::end_frame() {
    if (!link) return;
    int own = port ? port->own() : 1, count = port ? port->count() : 1;
    uint8_t states[LinkPort::MAX] = {};
    uint8_t* p = bank();
    uint8_t* mine = p + 0x100;                    // a cabinet's own block is always first
    if (port && !link_lost) {
        if (!port->exchange(link_frame, uint8_t(link_state), mine, states, link_blocks.data())) {
            link_lost = true;
            if (log_on) fprintf(stderr, "comm link lost at frame %llu\n", (unsigned long long)*log_frame);
        }
        link_frame++;
    } else states[0] = uint8_t(link_state);
    if (link_lost) { if (link_state >= 2) status1 = 0x4000; return; }   // phase 2: the game's link error
    if (link_state < 2) return;
    status0 = uint16_t((status0 + 1) & 0xff);     // the board is alive: the low byte ticks
    if (link_state == 2) {
        bool all = true;
        for (int i = 0; i < count; i++) all = all && states[i] >= 2;
        if (!all) return;
        link_state = 3;
        status1 = uint16_t(0x2000 | count << 5 | own);
        if (log_on) fprintf(stderr, "comm linked: status1 %04x frame %llu\n", status1, (unsigned long long)*log_frame);
    }
    // then all cabinets as a ring brings them: slot j (1..count) holds the
    // cabinet j places before this one (the game's 0x18664), the last this
    // cabinet's own block come round again
    const int blk = block_size();
    if (port)
        for (int j = 1; j <= count; j++) {
            int from = ((own - 1 - j) % count + count) % count;   // 0-based cabinet
            if (0x100 + (j + 1) * blk > 0x10000) break;
            memcpy(p + 0x100 + j * blk, link_blocks.data() + from * LinkPort::BLOCK, size_t(blk));
        }
    if (log_on && *log_frame % 300 == 0) {
        fprintf(stderr, "comm blocks frame %llu own:", (unsigned long long)*log_frame);
        for (int i = 0; i < 24; i++) fprintf(stderr, " %02x", p[0x100 + i]);
        fprintf(stderr, " | slot1:");
        for (int i = 0; i < 24; i++) fprintf(stderr, " %02x", p[0x100 + block_size() + i]);
        fprintf(stderr, "\n");
    }
    uint16_t c = uint16_t((p[4] << 8 | p[5]) + 1);
    p[4] = uint8_t(c >> 8); p[5] = uint8_t(c);
}

void CommBoard::log_end_frame() {
    if (!log_on || !ram_n) return;
    fprintf(stderr, "comm ram writes frame %llu: %u at 0x%04x-0x%04x bank %u\n",
            (unsigned long long)(log_frame ? *log_frame : 0), ram_n, ram_lo, ram_hi, commbank & 1);
    ram_lo = ~0u; ram_hi = 0; ram_n = 0;
}

// The registers as the board's 68000-side logic answers the host (MAME's
// ioregs_r: values the host waits for; the real meaning is unknown).
uint16_t CommBoard::ioreg_r(int reg) {
    switch (reg) {
    case 0x00: return 1;       // the host waits for non-zero, then writes 0
    case 0x10: return 5;       // receive status (MAME's placeholder)
    case 0x18: return 5;       // send status
    case 0x82: return 0xa0;
    case 0x88: return status0;
    case 0x8a: return status1;
    }
    return 0;
}

// The host's commands to the board's 68000: 0x8000 | cmd << 12 | arg written to
// reg 0x88; the board answers by clearing bit 15 (the low 12 bits: 0 = good).
void CommBoard::mailbox(uint16_t v) {
    int cmd = v >> 12 & 7, arg = v & 0xfff;
    uint16_t reply = 0;
    if (cmd == 3) commbank = uint16_t(arg & 1);
    if (cmd == 7 && link) { link_state = 2; status1 = 0; }
    if (log_on) fprintf(stderr, "comm mailbox cmd %d arg %03x -> %04x frame %llu\n", cmd, arg, reply,
                        (unsigned long long)(log_frame ? *log_frame : 0));
    status0 = reply;
}

void CommBoard::ioreg_w(int reg, uint16_t v) {
    switch (reg) {
    case 0x40: recv_offset = uint16_t(recv_offset >> 8 | v << 8); break;
    case 0x42: recv_size = uint16_t(recv_size >> 8 | v << 8); break;
    case 0x44: send_offset = uint16_t(send_offset >> 8 | v << 8); break;
    case 0x46: send_size = uint16_t(send_size >> 8 | v << 8); break;
    case 0x88:
        status0 = v; cpu_reset = false; irq2 = true;
        if (v & 0x8000) mailbox(v);   // the board always answers (MAME: its 68000 does)
        break;
    case 0x8a: status1 = v; break;
    case 0xc0:
        cpu_reset = v == 0;
        if (v == 0 && link_state) { link_state = 0; status1 = 0; }   // board off: out of the link until init again
        break;
    }
}

// 0x00000-0x0FFFF comm RAM (bytes as the host sees them);
// 0x10000-0x101FF registers: one 16-bit register in the upper half of each
//   32-bit word (register = byte offset / 2), byte-swapped on the way;
// 0x20000-0x3FFFF the 68000's RAM: one 16-bit word in the upper half of each
//   32-bit word, byte-swapped.
uint64_t CommBoard::read64(uint32_t a, uint64_t mask) {
    host_accesses++;
    if (a < 0x10000) {
        uint64_t r = 0;
        const uint8_t* p = bank() + a;
        if (log_on) log_ram(false, a);
        for (int i = 0; i < 8; i++) r = r << 8 | p[i];
        return r & mask;
    }
    uint64_t r = 0;
    for (int half = 0; half < 2; half++) {
        if (!((mask >> (32 - half * 32)) & 0xffff0000u)) continue;
        uint32_t o = a + uint32_t(half) * 4;
        uint16_t v = 0;
        if (o >= 0x10000 && o < 0x10200) {
            int reg = int((o - 0x10000) / 4) * 2;
            uint16_t x = ioreg_r(reg);
            if (log_on) log_reg("r", reg, x);
            v = swap16(x);
        }
        else if (o >= 0x20000 && o < 0x40000) v = swap16(m68k_ram[(o - 0x20000) / 4]);
        r |= uint64_t(v) << (48 - half * 32);
    }
    return r;
}

void CommBoard::write64(uint32_t a, uint64_t data, uint64_t mask) {
    host_accesses++;
    if (a < 0x10000) {
        uint8_t* p = bank() + a;
        if (log_on) { log_ram(true, a); ram_n++; if (a < ram_lo) ram_lo = a; if (a + 7 > ram_hi) ram_hi = a + 7; }
        for (int i = 0; i < 8; i++)
            if ((mask >> (56 - i * 8)) & 0xff) p[i] = uint8_t(data >> (56 - i * 8));
        return;
    }
    for (int half = 0; half < 2; half++) {
        int sh = 48 - half * 32;
        if (!((mask >> sh) & 0xffff)) continue;
        uint32_t o = a + uint32_t(half) * 4;
        uint16_t v = swap16(uint16_t(data >> sh));
        if (o >= 0x10000 && o < 0x10200) {
            int reg = int((o - 0x10000) / 4) * 2;
            if (log_on) log_reg("w", reg, v);
            ioreg_w(reg, v);
        }
        else if (o >= 0x20000 && o < 0x40000) {
            uint16_t& w = m68k_ram[(o - 0x20000) / 4];
            uint16_t m = swap16(uint16_t(mask >> sh));
            w = uint16_t((w & ~m) | (v & m));
        }
    }
}

} // namespace m3
