// The Model 3 communication board (837-11861), as the main CPU sees it at
// 0xC0000000-0xC003FFFF. Our code, from the behaviour MAME 0.289's
// sega/m3comm.cpp (BSD-3-Clause, MetalliC) gives it. TECHNICAL.md 2c.
//
// The board has its own 68000, 128 KB of shared "comm RAM" (two 64 KB
// banks; the host sees the bank the 68000 selected) and 64 KB of 68000 RAM.
// The game downloads the 68000's program into that RAM and starts it.
// Stage 2 models the memories and registers only (enough for the game's RAM
// test and download: LINK ID SINGLE runs as in MAME); running the 68000 and
// carrying the frames over the network is stage 10 (LAN link).
#pragma once
#include <cstdint>
#include <vector>

namespace m3 {

// The other cabinets, as the simulated board sees them (src/net/ for the LAN).
// Lock-step: every video frame each cabinet gives its state and its block and
// gets everyone's; exchange blocks until all have arrived.
struct LinkPort {
    static constexpr int BLOCK = 0x400;   // one cabinet's data at most (the game's size at 68000 RAM +0x404: PE 0x350, Scud 0x400)
    static constexpr int MAX = 8;
    virtual ~LinkPort() = default;
    virtual int own() const = 0;          // 1 = master, 2.. slaves
    virtual int count() const = 0;        // cabinets in the link
    // states[i], blocks + i * BLOCK: cabinet i + 1's; false: the link is lost
    virtual bool exchange(uint32_t frame, uint8_t state, const uint8_t* block,
                          uint8_t* states, uint8_t* blocks) = 0;
};

class CommBoard {
public:
    // host side: a = offset from 0xC0000000, 8-byte aligned; MAME masks
    uint64_t read64(uint32_t a, uint64_t mask);
    void write64(uint32_t a, uint64_t data, uint64_t mask);
    void reset();

    // the 68000 side (stage 10): its view of the memories
    std::vector<uint8_t> comm_ram = std::vector<uint8_t>(0x20000);   // host byte order
    std::vector<uint16_t> m68k_ram = std::vector<uint16_t>(0x8000);  // 68000 words
    uint16_t commbank = 0;             // bit 0: which 64 KB of comm_ram is mapped
    uint16_t status0 = 0, status1 = 0; // shared status words (host <-> 68000)
    uint16_t recv_offset = 0, recv_size = 0, send_offset = 0, send_size = 0;
    bool cpu_reset = true;             // the 68000 is held in reset until the host lets it go
    bool irq2 = false;                 // raised when the host writes status0
    uint64_t host_accesses = 0;
    bool link = false;                 // the simulated board answers (link play); false: SINGLE as before
    LinkPort* port = nullptr;          // the other cabinets (null: a lone linked cabinet, study only)
    uint32_t link_frame = 0;           // frames exchanged
    bool link_lost = false;
    std::vector<uint8_t> link_blocks = std::vector<uint8_t>(LinkPort::MAX * LinkPort::BLOCK);

    // debug (M3_LOG_COMM): register traffic with the frame and pc, and per
    // frame the span of comm RAM the host wrote; set by Model3
    const uint64_t* log_frame = nullptr;
    const uint32_t* log_pc = nullptr;
    void log_end_frame();
    void end_frame();                  // once per video frame, after the CPU's frame
    // one cabinet's block as the game set it before the start (68000 RAM +0x404; TECHNICAL 2d, 14)
    int block_size() const { int b = m68k_ram[0x404 / 2]; return b >= 0x40 && b <= LinkPort::BLOCK ? b : 0x350; }
    int link_state = 0;                // 0 off, 1 waiting for init (cmd 7), 2 linking, 3 linked

private:
    uint16_t ioreg_r(int reg);         // reg: MAME's byte offset (0x00-0xFE)
    void ioreg_w(int reg, uint16_t v);
    void mailbox(uint16_t v);
    bool log_on = false;
    uint32_t ram_lo = ~0u, ram_hi = 0, ram_n = 0;     // comm RAM written this frame
    uint32_t rd_last[0x80] = {};                      // last logged read per register (value | pc)
    std::vector<uint64_t> ram_seen;                  // (pc, write, offset/0x100) first seen
    void log_ram(bool w, uint32_t a);
    void log_reg(const char* what, int reg, uint16_t v);
    uint8_t* bank() { return comm_ram.data() + ((commbank & 1) ? 0x10000 : 0); }
};

} // namespace m3
