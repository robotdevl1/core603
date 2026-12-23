// The Real3D Pro-1000's memories as the main board fills them: culling RAM
// (scene graph nodes), display list RAM, polygon RAM (models), the texture
// sheets and the texture FIFO. Our code; the formats as MAME 0.289's
// model3_v.cpp describes them (BSD-3-Clause, R. Belmont, Ville Linde).
// All words are stored as the Real3D sees them (the game writes them
// little-endian: the DMA byte-swaps the CPU's big-endian view).
#pragma once
#include <cstdint>
#include <algorithm>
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
    bool light_past_white = false;    // Step 2.x: the scene's light may pass 1, as Step 1.5's always does (a game's choice; TECHNICAL 5d)
    bool shrunk_normals = false;      // a model its matrix shrinks takes less of the sun, unless its node gives the scale (a game's choice; TECHNICAL 5 "A shrunk model's light")
    bool graded_contour = false;      // the contour test leaves the texture format with 16 levels of alpha (7) alone (a game's choice; TECHNICAL 5 "Contour and the graded format")
    float units_per_metre = 1;        // the size of the game's world (a game's fact): smooth motion's limits are metres (TECHNICAL 5b "Smoothing: a world of another scale")
    const uint32_t* vrom = nullptr;   // word address 0 = MAME's m_vrom[0]
    uint32_t vrom_words = 0;
    uint64_t frames = 0;              // display lists ended
    uint64_t texture_uploads = 0;
    // texture sheet regions changed since the renderer last looked (per page, 32x32 cells)
    std::vector<uint8_t> tex_dirty = std::vector<uint8_t>(2 * 32 * 64, 1);
    // the pages of culling RAM, display list RAM and polygon RAM (4 KB each) as
    // last written: a stamp per page, so a copy for the scene thread takes only
    // what changed (refresh_from; TECHNICAL 5a "The scene thread"). The board
    // never reads them.
    static constexpr int PAGE_SHIFT = 10;   // in words
    enum { CULLING, DISPLAY_LIST, POLYGON, MEMS };
    std::vector<uint32_t> stamps[MEMS] = {std::vector<uint32_t>((0x400000 / 4) >> PAGE_SHIFT, 1),
                                          std::vector<uint32_t>((0x100000 / 4) >> PAGE_SHIFT, 1),
                                          std::vector<uint32_t>((0x400000 / 4) >> PAGE_SHIFT, 1)};
    uint32_t stamp = 1;   // given to a page written now; raised by each refresh_from
    void touch(int mem, uint32_t word) { stamps[mem][word >> PAGE_SHIFT] = stamp; }
    void touch(int mem, uint32_t from, uint32_t to) {   // words [from, to)
        for (uint32_t p = from >> PAGE_SHIFT; p <= (to - 1) >> PAGE_SHIFT && p < stamps[mem].size(); p++) stamps[mem][p] = stamp;
    }
    void touch_all() { for (auto& v : stamps) std::fill(v.begin(), v.end(), stamp); }

    // a copy of what a scene is built from (the three memories, step, VROM): starts
    // empty, then refresh_from copies the pages the live memories changed since;
    // returns the bytes copied. Its texture memories stay empty.
    static Real3D scene_copy();
    size_t refresh_from(Real3D& live);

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
