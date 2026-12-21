// One Musashi 68000 core serves every 68000 of the machine (the sound
// board's, the DSB2's): each board keeps its own Musashi context and makes
// itself the current bus while it runs. Our code (MIT).
#pragma once
#include <cstdint>
#include <mutex>

namespace m3 {

struct M68kBus {
    virtual ~M68kBus() = default;
    virtual uint8_t read8(uint32_t a) = 0;
    virtual uint16_t read16(uint32_t a) = 0;
    virtual void write8(uint32_t a, uint8_t v) = 0;
    virtual void write16(uint32_t a, uint16_t v) = 0;
    // interrupt acknowledge (Musashi's callback): the vector, or
    // 0xffffffff for an autovector (the default)
    virtual int int_ack(int /*level*/) { return int(0xffffffffu); }
};

// the board whose 68000 is running now (set before m68k_execute)
extern M68kBus* g_m68k_bus;
// held by every use of the shared core (a board's reset, its run): boards
// of different threads take turns (a board powered on on another thread,
// as the menus' logo run, beside the game's sound; docs/TECHNICAL 6 "One
// 68000 core, several threads")
std::recursive_mutex& m68k_lock();

} // namespace m3
