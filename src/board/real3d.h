// The Real3D Pro-1000's memories as the main board fills them: culling RAM
// (scene graph nodes), display list RAM, polygon RAM (models), the texture
// sheets and the texture FIFO. Our code; the formats as MAME 0.289's
// model3_v.cpp describes them (BSD-3-Clause, R. Belmont, Ville Linde).
// All words are stored as the Real3D sees them (the game writes them
// little-endian: the DMA byte-swaps the CPU's big-endian view).
#pragma once
#include <cstdint>
#include <vector>

namespace m3 {

struct Real3D {
    std::vector<uint32_t> culling_ram = std::vector<uint32_t>(0x400000 / 4);
    std::vector<uint32_t> display_list_ram = std::vector<uint32_t>(0x100000 / 4);
    std::vector<uint32_t> polygon_ram = std::vector<uint32_t>(0x400000 / 4);
    std::vector<uint32_t> texture_fifo = std::vector<uint32_t>(0x100000 / 4);
    std::vector<uint16_t> texture_ram[2] = {std::vector<uint16_t>(2048 * 1024), std::vector<uint16_t>(2048 * 1024)};
    uint32_t texture_fifo_pos = 0;
    int step = 0x10;                  // the board's step (BCD): node and vertex formats differ before 1.5
    const uint32_t* vrom = nullptr;   // word address 0 = MAME's m_vrom[0]
    uint32_t vrom_words = 0;
    uint64_t frames = 0;              // display lists ended
    uint64_t texture_uploads = 0;
    // texture sheet regions changed since the renderer last looked (per page, 32x32 cells)
    std::vector<uint8_t> tex_dirty = std::vector<uint8_t>(2 * 32 * 64, 1);

    void upload_texture(uint32_t header, const uint32_t* data);
    void flush_texture_fifo();
    const uint32_t* vrom_ptr(uint32_t word) const {
        return (word < vrom_words) ? vrom + word : nullptr;
    }
private:
    void write16(int x, int y, int w, int h, int page, const uint16_t* data);
    void write8(int x, int y, int w, int h, int page, bool upper, bool lower, const uint16_t* data);
    void mark(int page, int x, int y, int w, int h);
};

} // namespace m3
