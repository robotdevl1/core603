// The game's own 8x16 font for the menus' arcade look (TECHNICAL 10c),
// made on the player's machine: cut from the tile generator's character RAM
// on the attract's run (ui::run_to_logo), kept as data/<set>/font.png (a sheet
// of 16 x 6 glyphs, codes 0x20-0x7f, 8x16 each: the outline black, the body
// white, the rest clear, so one tint colours the body). Our code; nothing of
// the game is in the program.
#pragma once
#include "arcade_look.h"
#include <cstdint>
#include <string>
#include <vector>

namespace m3 { class Model3; }

namespace ui {

constexpr int GAME_FONT_COLS = 16, GAME_FONT_ROWS = 6;   // codes 0x20 + row * 16 + col
constexpr int GAME_GLYPH_W = 8, GAME_GLYPH_H = 16;
constexpr int GAME_FONT_W = GAME_FONT_COLS * GAME_GLYPH_W, GAME_FONT_H = GAME_FONT_ROWS * GAME_GLYPH_H;   // 128 x 96

// a game's font sheet: cells of cw x ch, 16 a row, codes 0x20 + row * 16 +
// col (game_font_code); the 8x16 two-colour form above (the body white, to be
// tinted) or a game's own (ArcadeLook font_*: its cell, full colour); adv: each
// glyph's advance in its pixels (empty: the cell's width, all the same)
struct GameFont {
    int cw = GAME_GLYPH_W, ch = GAME_GLYPH_H, rows = GAME_FONT_ROWS;
    bool full_colour = false, ascii = false;
    float line = 1.0f;   // ArcadeLook::font_line
    float narrow = 1.0f;   // ArcadeLook::font_narrow
    std::vector<uint32_t> rgba;
    std::vector<uint8_t> adv;
    // a game's own font only: a picture its font_cut may make on the same
    // run, repeated across the title screen in place of the chequered band
    // (ArcadeLook::strip_k; strip.png beside font.png); empty: the band
    std::vector<uint32_t> strip;
    int strip_w = 0, strip_h = 0;
    bool empty() const { return rgba.empty(); }
    int sheet_w() const { return GAME_FONT_COLS * cw; }
    int sheet_h() const { return rows * ch; }
    // the 8x16 two-colour form (Daytona 2's, Scud's): sized in whole multiples, tinted
    bool classic() const { return cw == GAME_GLYPH_W && ch == GAME_GLYPH_H && !full_colour && adv.empty(); }
};
// the set's form (cell, rows, colour, codes) with no glyphs yet
GameFont game_font_form(const std::string& set);

// the sheet from a board on its attract (Daytona 2: the font in the tile RAM
// from ~2000 on; Scud Race Plus: all through the attract); false when the
// glyphs do not look like it
bool make_game_font(const m3::Model3& b, std::vector<uint32_t>& rgba);
inline std::string game_font_path(const std::string& set_dir) { return set_dir + "/font.png"; }
// font.png (and font.adv, a byte a glyph, when it has advances; strip.png,
// when it has a strip) in a set's folder
bool save_game_font(const std::string& set_dir, const GameFont& f);
// the set's font from its folder (false: none, or not the set's form)
bool load_game_font(const std::string& set_dir, const std::string& set, GameFont& f);
// the attract's frame it is cut at (no inputs, the clock fixed; gone by the title screen, 4400)
constexpr uint64_t GAME_FONT_FRAME = 2000;
// the font's place in the tile RAM: the top half's tile word for code 0 (the
// bottom half's | 0x8000); Scud Race Plus holds the same glyphs, pixel for
// pixel, at another place (TECHNICAL 10c); 0: none known (the game's
// ArcadeLook, arcade_look.h)
inline uint16_t game_font_base(const std::string& set) { return arcade_look(set).font_base; }
inline bool has_game_font(const std::string& set) { return game_font_base(set) != 0 || bool(arcade_look(set).font_cut); }

// our own glyphs, in the game's style (2-pixel strokes, a black outline all
// round), for what the font has not: a row of the sheet after the game's,
// codes 0x80 on: '%', the arrows up and down, a middle dot
constexpr int GAME_OWN_GLYPHS = 14;
constexpr uint8_t GAME_MISSING = 0x84;   // our negative '?' for a character the font lacks
constexpr int GAME_SHEET_ROWS = GAME_FONT_ROWS + 1;   // the sheet the menus draw from
// the game's sheet (128x96) with our row added (128x112)
std::vector<uint32_t> game_sheet_with_own(const std::vector<uint32_t>& font);

// our text's code point to the font's code (0x20-0x83); the font holds other
// glyphs at some ASCII codes (TECHNICAL 10c), so: '-' is drawn with the bar at
// '&', '&' with '{', '_' with '-', ◀ ▶ (U+25C0, U+25B6; also ◄ ►) are '}' '~',
// '×' is '*'; what it has not ('#', '$', '%', '@', '^', '`', '|', '{', '}',
// '~', anything else) is a space; '%', the arrows up and down (also ←→ as
// ◀ ▶, ‹ › too) and '·' are ours (0x80-0x83)
uint8_t game_font_code(uint32_t cp);
// a font whose codes are ASCII as they are (GameFont::ascii): ASCII itself,
// '·' and the arrows up and down at 0x81-0x83 (as above), ◀ ▶ at 0x8E 0x8F,
// anything else GAME_MISSING
constexpr uint8_t GAME_LEFT = 0x8E, GAME_RIGHT = 0x8F;
uint8_t game_font_code(uint32_t cp, bool ascii);
// text for the font: "…" as "...", dashes as '-', accented letters plain
std::string game_plain(const std::string& utf8);

} // namespace ui
