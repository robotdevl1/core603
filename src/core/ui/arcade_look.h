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

namespace m3 { class Model3; }

namespace ui {

struct GameFont;   // game_font.h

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
    uint64_t title_frame = 0;     // the attract's frame for the title picture (title_picture.h); 0: none
    float title_centre_x = 0.5f;  // the title picture's crop: centred across at this fraction of its width
    bool title_plain = false;     // the title picture drawn without bloom, in the arcade's lighting
    bool title_mirror = false;    // the title picture mirrored left to right (title_centre_x is then in the mirrored picture)
    // the game's own finish on the title picture once it is drawn, cut and
    // mirrored (rgba 0xAABBGGRR, w x h; the title's texture sheets, 2048x1024
    // 16-bit texels each); empty: none
    std::function<void(std::vector<uint32_t>& rgba, int w, int h, const std::vector<uint16_t>& sheet0,
                       const std::vector<uint16_t>& sheet1)> title_finish;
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
