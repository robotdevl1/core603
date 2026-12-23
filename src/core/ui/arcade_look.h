// The arcade look's facts about a game's attract (core split step 5c1;
// TECHNICAL 18): where the logo, the font and the title picture are taken
// from. The core names no game: each game registers its sets' looks at
// start-up (Cab603's: cab::register_arcade_looks, games/cab_prepare.*).
// Our code (MIT).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace m3 { class Model3; struct SceneVertex; }

namespace ui {

struct GameFont;   // game_font.h
class Canvas;      // canvas.h

// Moving water behind the title picture (ArcadeLook::title_split): drawn by
// ui.frag (mode 4) wherever the split picture lets it through. Colours 0..255
// a channel; seen from below: a light pattern on the surface overhead, in
// perspective from the picture's top to `horizon` (a fraction of its height).
struct TitleWater {
    float top[3] = {}, deep[3] = {};   // the water's own colour at the top and at the bottom
    float shaft[3] = {};               // added in the light shafts
    float line[3] = {};                // added on the pattern's bright lines
    float horizon = 0.45f;
    float tiles = 2.2f;                // the pattern's repeats across the picture's top
    float squash = 0.8f;               // its depth against its width
    float motion = 1.0f;               // how much it moves (0: still)
    // the picture's own layers (ArcadeLook::title_layer; front to back) seen
    // through moving water, each out of step with the others, in thousandths
    // of the picture's height: ripple, a small wobble all over; sway, sideways,
    // none at the bottom and all of it at the top (what grows from the ground)
    static constexpr int LAYERS = 4;
    float ripple[LAYERS] = {}, sway[LAYERS] = {};
};
// the light pattern: a square tile that repeats (0xAABBGGRR), from the player's own sheets
struct TitleLight { std::vector<uint32_t> px; int size = 0; };

struct ArcadeLook {
    uint64_t logo_frame = 0;      // the frame after power on (no inputs) its title screen shows the whole logo; 0: none known
    int logo_version = 1;         // how its logo is made: raised when that changes (logo.version; logo.h)
    bool logo_3d = false;         // the logo is the title's 3D, else its tile layers
    uint16_t font_base = 0;       // the game font's place in the tile RAM (game_font.h); 0: none
    // a font the game makes its own way on the logo's run (not at font_base):
    // font_step before each frame (f from the run's power on: to make the
    // attract draw it), font_cut after each frame into the sheet until it
    // returns true (done), by frame font_last at the latest; the sheet's form
    // below (game_font.h GameFont)
    std::function<void(m3::Model3&, uint64_t f)> font_step;
    std::function<bool(const m3::Model3&, uint64_t f, GameFont&)> font_cut;
    uint64_t font_last = 0;
    int font_cell_w = 8, font_cell_h = 16;   // a glyph's cell in the sheet (16 a row, codes from 0x20)
    int font_rows = 6;                       // the sheet's rows as the game makes it
    bool font_ascii = false;      // its codes are ASCII as they are (no glyph kept at another code; game_font_code)
    bool font_full_colour = false;   // drawn in its own colours (not tinted: only made darker or fainter)
    float font_line = 1.0f;       // its line's height against the 8x16 font's at a size (16 x mult pixels at 1080 lines)
    float font_narrow = 1.0f;     // its letters' width at the two smaller sizes (rows and hints; a page's name as it is): below 1 for very wide letters
    uint64_t title_frame = 0;     // the attract's frame for the title picture (title_picture.h); 0: none
    int title_hud = 3;            // the title picture leaves out viewports of this priority and up (the HUD: insets, emblems; at most 3)
    float title_centre_x = 0.5f;  // the title picture's crop: centred across at this fraction of its width
    // the rest of the crop: drawn title_size times the window, title_top of that
    // height cut off its top; title_view below 1: the arcade's view that much
    // smaller, what lies past its edges drawn too (RenderSettings::zoom)
    float title_size = 1.2f, title_top = 0.0f, title_view = 1.0f;
    bool title_plain = false;     // the title picture drawn without bloom, in the arcade's lighting
    bool title_mirror = false;    // the title picture mirrored left to right (title_centre_x is then in the mirrored picture)
    // the game's own finish on the title picture once it is drawn, cut and
    // mirrored (rgba 0xAABBGGRR, w x h; the title's texture sheets, 2048x1024
    // 16-bit texels each); empty: none
    std::function<void(std::vector<uint32_t>& rgba, int w, int h, const std::vector<uint16_t>& sheet0,
                       const std::vector<uint16_t>& sheet1)> title_finish;
    // instead of it, for moving water (title_water) behind the picture: each
    // pixel's share of water put in its alpha, its colour left without that
    // share (premultiplied: what is drawn is colour + share x water), and the
    // light pattern cut from the sheets. False (nothing changed): drawn as it is
    std::function<bool(std::vector<uint32_t>& rgba, int w, int h, const std::vector<uint16_t>& sheet0,
                       const std::vector<uint16_t>& sheet1, TitleLight& light)> title_split;
    TitleWater title_water;
    // with title_split: the title drawn as title_layers pictures (2 to
    // TitleWater::LAYERS) that move apart. Which one a model is in, by its
    // first vertex (view space): 0 the front one, ... title_layers - 1 the
    // back one; -1 the plain backdrop (in all of them). 0 layers: one picture
    int title_layers = 0;
    std::function<int(const m3::SceneVertex& first)> title_layer;
    // a tile-layer logo made the game's own way from the board at logo_frame
    // (rgba 0xAABBGGRR, w x h; false: not on the screen); empty: the
    // core's make_tile_logo (logo.h)
    std::function<bool(const m3::Model3&, std::vector<uint32_t>& rgba, int& w, int& h)> tile_logo;
    // the menus' own colours in this look (0xRRGGBB; frontend.cpp
    // draw_arcade_menu): menu_band the band under a page's name in flat
    // stripes, top to bottom (empty: the chequered band and its line);
    // menu_edge the panels' lines, the sections' rules and the scroll bar;
    // the chosen row's bar from menu_bar_l to menu_bar_r (fainter at the
    // right). menu_edge set: the menus' colours are the game's, the
    // Settings' Menu colour row is not shown
    std::vector<uint32_t> menu_band;
    // instead of it, the game's own band, under a page's name and on the title
    // screen: drawn across the window, its middle at y; name_w the name's
    // width over its middle (0: the title screen, no name); time in seconds
    std::function<void(Canvas&, float y, float name_w, float time, float alpha)> band_draw;
    uint32_t menu_edge = 0, menu_bar_l = 0, menu_bar_r = 0;
    bool menu_labels_small = false;   // a page's labels all at the hints' size (else a too long one only)
    // the title's strip (GameFont::strip, cut by font_cut with the font):
    // drawn across in place of the chequered band, its pixels strip_k
    // output pixels each at 1080 lines (a whole multiple, nearest)
    float strip_k = 2.0f;
};

// at start-up, before any thread reads them (written once, read-only after)
void set_arcade_look(const std::string& set, const ArcadeLook& look);
// a set not registered: the defaults (no logo, font or title picture made)
// (set "": no game made yet, the first start's ROMs screen: a program may
// register its menus' colours there)
const ArcadeLook& arcade_look(const std::string& set);

} // namespace ui
