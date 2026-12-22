// The Model 3 tile generator: four 64x64-tile layers (8x8 tiles, 4 or 8
// bits per pixel), RGB555 palette with a transparency bit, per-line scroll
// and per-line 32-pixel stencil masks. Drawn in software (our code; the
// behaviour as MAME 0.289's model3_v.cpp draws it, BSD-3-Clause,
// R. Belmont, Ville Linde). TECHNICAL.md 4.
#pragma once
#include <cstdint>
#include <vector>

namespace m3 {
class Model3;

// what the tile generator draws from: the board's memories, or a copy of
// them the game thread hands to the picture thread (TileMem)
struct TileSrc {
    const uint8_t* char_ram;      // 1 MB
    const uint8_t* tile_ram;      // 32 KB
    const uint8_t* palette_ram;   // 128 KB
    uint16_t layer_priority;
    uint64_t layer_scroll[2];
    // our course select over Daytona's (TECHNICAL 15 "Our course select in
    // the window"): layers not drawn (bit per layer), and a rectangle of one
    // layer left out (arcade pixels, x0 <= x < x1, y0 <= y < y1; layer -1 none)
    uint8_t layers_off = 0;
    struct Cut { int layer = -1; int x0 = 0, y0 = 0, x1 = 0, y1 = 0; } cut;
    // the colour offsets of layers 0/1 and 2/3, as the board has them (docs/TECHNICAL 5)
    uint32_t colour_offset[2] = {0, 0};
    static TileSrc of(const Model3& b);
};

struct TileMem {
    std::vector<uint8_t> char_ram = std::vector<uint8_t>(0x100000), tile_ram = std::vector<uint8_t>(0x8000),
                         palette_ram = std::vector<uint8_t>(0x20000);
    uint16_t layer_priority = 0;
    uint64_t layer_scroll[2] = {};
    uint8_t layers_off = 0;   // as TileSrc's (set by the game thread, not by copy_from)
    TileSrc::Cut cut;
    uint32_t colour_offset[2] = {0, 0};
    void copy_from(const Model3& b);
    TileSrc src() const { return {char_ram.data(), tile_ram.data(), palette_ram.data(), layer_priority, {layer_scroll[0], layer_scroll[1]}, layers_off, cut, {colour_offset[0], colour_offset[1]}}; }
};

struct TileGen {
    static constexpr int W = 496, H = 384;
    // draws the layers of one priority (false: below the 3D, true: above)
    // into rgba (width x H, 0xAABBGGRR), leaving transparent pixels as they
    // are; screen column x of the arcade picture lands at x + (width - W) / 2
    // (width > W: the layers continue sideways for widescreen)
    // moving_rows (H bytes, optional): set to 1 for the lines a layer moves
    // by its per-line scroll (a banner going across)
    static void draw(const TileSrc& b, bool above_3d, uint32_t* rgba, int width = W, uint8_t* moving_rows = nullptr);
    static void draw(const Model3& b, bool above_3d, uint32_t* rgba, int width = W, uint8_t* moving_rows = nullptr) {
        draw(TileSrc::of(b), above_3d, rgba, width, moving_rows);
    }
    // one layer, for debugging (debug: 1 ignore enable, 2 ignore stencil, 4 ignore transparency)
    static void draw_one(const Model3& b, int layer, uint32_t* rgba, int width, int debug);
    // one layer's whole width (512 x H, 0 = transparent): x scroll 0, its y
    // scroll and the enable bit kept, the stencil left out (SB's sky, TECHNICAL 15)
    static void draw_plane(const Model3& b, int layer, uint32_t* rgba);
    // one tile (its tile-map word t, as layer `layer` would draw it) as 8x8 RGBA, 0 = transparent
    static void tile_rgba(const Model3& b, int layer, uint16_t t, uint32_t* out);
    // convenience: black, below-layers, (3D would go here), above-layers
    static void draw_all(const Model3& b, std::vector<uint32_t>& rgba);
};

} // namespace m3
