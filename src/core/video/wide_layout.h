// Widescreen layout: what the core does with a wide picture, and the hook a
// game supplies for its own rules (TECHNICAL.md 11; the core split, step 4).
// The core alone gives plain widescreen: full-screen viewports fill the
// width, the 2D layer above the 3D stays 4:3 in the middle unless it covers
// the whole picture (cover_sides). A game's WideLayout may move its HUD out
// to the sides or spread a select screen (Cab603's: hud_spread.h).
#pragma once
#include <cstdint>
#include <vector>

namespace m3 {
struct Scene;

// A game's own layout, one per renderer (VkRenderer::set_layout), asked once
// a frame, never per polygon. It may keep state from frame to frame.
struct WideLayout {
    virtual ~WideLayout() = default;
    // once a frame (widescreen, the layers wider than 496): is this picture
    // laid out the game's way? false: plain widescreen
    virtual bool frame(const Scene& s, int layer_w) = 0;
    // when the 2D layers were redrawn, after frame() (whatever it answered):
    // if it said true, above (layer_w x 384, the arcade's 496 columns in the
    // middle) is rewritten and drawn its whole width; overlay (the game's own
    // HUD, layer_w x 384, or null) laid out in place before it is put over
    // above. moving_rows (384, or null): lines the layer scrolls across
    virtual void layers(const Scene& s, uint32_t* above, uint32_t* overlay, int layer_w,
                        const uint8_t* moving_rows) = 0;
    // after frame() said true: per viewport its shift in arcade pixels;
    // side: the arcade pixels the wide picture adds a side
    virtual void viewport_shifts(const Scene& s, float side, std::vector<float>& shift) = 0;
};

// plain widescreen: a layer that covers the arcade's whole picture (a screen
// of its own, a flash, a fade over the 3D) gets its sides filled with each
// line's end pixels; false (unchanged) when it does not cover it
bool cover_sides(uint32_t* layer, int layer_w);

} // namespace m3
