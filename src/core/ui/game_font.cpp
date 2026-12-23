// The game's 8x16 font cut from the tile RAM (see game_font.h). Our code.
#include "game_font.h"
#include "logo.h"
#include "../board/model3.h"
#include "../tools/image.h"
#include <algorithm>
#include <cstdio>

namespace ui {

namespace {
// character c's two halves: the 4-bit tile word base + c (game_font_base:
// Daytona 2 0x1e60, Scud 0x0130), the bottom half with bit 15 set; a word's
// pattern is (t << 1) | (t >> 15), 32 bytes a pattern, a row a little-endian
// word, pixel x in bits 28 - 4x
int index_at(const std::vector<uint8_t>& ch, uint16_t t, int x, int y) {
    const uint32_t pat = ((uint32_t(t) << 1) & 0x7ffe) | (t >> 15);
    const size_t o = (size_t(pat) * 32 + size_t(y) * 4) & 0xfffff;
    const uint32_t v = uint32_t(ch[o]) | uint32_t(ch[o + 1]) << 8 | uint32_t(ch[o + 2]) << 16 | uint32_t(ch[o + 3]) << 24;
    return int(v >> (28 - 4 * x)) & 15;
}
}

bool make_game_font(const m3::Model3& b, std::vector<uint32_t>& rgba) {
    const uint16_t base = game_font_base(b.cfg.set);
    if (!base) return false;
    rgba.assign(size_t(GAME_FONT_W) * GAME_FONT_H, 0);
    int body_A = 0, other = 0, space = 0;
    for (int c = 0x20; c < 0x80; c++) {
        const int gx = ((c - 0x20) % GAME_FONT_COLS) * GAME_GLYPH_W, gy = ((c - 0x20) / GAME_FONT_COLS) * GAME_GLYPH_H;
        const uint16_t t = uint16_t((base + c) & 0x7fff);
        for (int half = 0; half < 2; half++)
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    const int i = index_at(b.char_ram, half ? uint16_t(t | 0x8000) : t, x, y);
                    // 1 the outline (the game's 8,8,8), 2 the body (white: tinted when drawn)
                    const uint32_t px = i == 1 ? 0xff080808u : i == 2 ? 0xffffffffu : 0;
                    rgba[size_t(gy + half * 8 + y) * GAME_FONT_W + size_t(gx + x)] = px;
                    if (i == 2 && c == 'A') body_A++;
                    if (i == 2 && c == ' ') space++;
                    if (i > 2) other++;
                }
    }
    // an A has a body, a space none, and only indices 0-2 are used
    return body_A >= 12 && space == 0 && other < 16;
}

GameFont game_font_form(const std::string& set) {
    const ArcadeLook& l = arcade_look(set);
    GameFont f;
    if (l.font_cut) {
        f.cw = l.font_cell_w; f.ch = l.font_cell_h; f.rows = l.font_rows;
        f.full_colour = l.font_full_colour; f.ascii = l.font_ascii; f.line = l.font_line; f.narrow = l.font_narrow;
    }
    return f;
}

bool save_game_font(const std::string& d, const GameFont& f) {
    if (f.rgba.size() != size_t(f.sheet_w()) * size_t(f.sheet_h())) return false;
    if (!write_png(game_font_path(d).c_str(), f.rgba.data(), f.sheet_w(), f.sheet_h(), true)) return false;
    const std::string sp = d + "/strip.png";
    if (f.strip.empty() || f.strip.size() != size_t(f.strip_w) * size_t(f.strip_h)) std::remove(sp.c_str());
    else if (!write_png(sp.c_str(), f.strip.data(), f.strip_w, f.strip_h, true)) return false;
    const std::string ap = d + "/font.adv";
    if (f.adv.empty()) { std::remove(ap.c_str()); return true; }
    FILE* o = std::fopen(ap.c_str(), "wb");
    if (!o) return false;
    const bool ok = std::fwrite(f.adv.data(), 1, f.adv.size(), o) == f.adv.size();
    return std::fclose(o) == 0 && ok;
}

bool load_game_font(const std::string& d, const std::string& set, GameFont& f) {
    f = game_font_form(set);
    int w = 0, h = 0;
    if (!load_png(game_font_path(d), f.rgba, w, h) || w != f.sheet_w() || h != f.sheet_h()) { f.rgba.clear(); return false; }
    if (arcade_look(set).font_cut) {   // a game's own font: its advances, when it has them
        if (FILE* i = std::fopen((d + "/font.adv").c_str(), "rb")) {
            f.adv.assign(size_t(GAME_FONT_COLS) * size_t(f.rows), 0);
            if (std::fread(f.adv.data(), 1, f.adv.size(), i) != f.adv.size()) f.adv.clear();
            std::fclose(i);
        }
        if (!load_png(d + "/strip.png", f.strip, f.strip_w, f.strip_h)) { f.strip.clear(); f.strip_w = f.strip_h = 0; }
    }
    return true;
}

uint8_t game_font_code(uint32_t cp, bool ascii) {
    if (!ascii) return game_font_code(cp);
    switch (cp) {
    case 0x25C0: case 0x25C4: case 0x2039: case 0x2190: return GAME_LEFT;
    case 0x25B6: case 0x25BA: case 0x203A: case 0x2192: return GAME_RIGHT;
    case 0x2191: case 0x25B2: return 0x81;
    case 0x2193: case 0x25BC: return 0x82;
    case 0xB7: case 0x2022: return 0x83;
    case 0xD7: return '*';
    case 0xA0: return ' ';
    }
    return cp >= 0x20 && cp < 0x7f ? uint8_t(cp) : GAME_MISSING;
}

uint8_t game_font_code(uint32_t cp) {
    switch (cp) {
    case '-': return '&';
    case '&': return '{';
    case '_': return '-';
    case 0x25C0: case 0x25C4: return '}';
    case 0x25B6: case 0x25BA: return '~';
    case 0xD7: return '*';
    case 0x2039: case 0x2190: return '}';
    case 0x203A: case 0x2192: return '~';
    case '%': return 0x80;
    case 0x2191: case 0x25B2: return 0x81;
    case 0x2193: case 0x25BC: return 0x82;
    case 0xB7: case 0x2022: return 0x83;
    case '~': return 0x85;
    // the ASCII the font lacks (its codes hold other glyphs): ours, after '~'
    case '#': return 0x86;
    case '$': return 0x87;
    case '@': return 0x88;
    case '^': return 0x89;
    case '`': return 0x8A;
    case '|': return 0x8B;
    case '{': return 0x8C;
    case '}': return 0x8D;
    }
    if (cp == ' ' || cp == 0xA0) return ' ';
    // anything else outside ASCII: our negative '?' (a block with the mark cut out)
    return cp > 0x20 && cp < 0x7f ? uint8_t(cp) : GAME_MISSING;
}

namespace {
// the bodies of our glyphs ('#'), 8x16; the outline is added round them ('o': outline inside)
const char* const OWN[GAME_OWN_GLYPHS][16] = {
    {"........", "........", ".##..##.", ".##..##.", ".....##.", "....##..", "....##..", "...##...",
     "...##...", "..##....", "..##....", ".##.....", ".##..##.", ".##..##.", "........", "........"},   // %
    {"........", "........", "........", "........", "...##...", "...##...", "..####..", "..####..",
     ".######.", ".######.", "........", "........", "........", "........", "........", "........"},   // up
    {"........", "........", "........", "........", ".######.", ".######.", "..####..", "..####..",
     "...##...", "...##...", "........", "........", "........", "........", "........", "........"},   // down
    {"........", "........", "........", "........", "........", "........", "........", "...##...",
     "...##...", "........", "........", "........", "........", "........", "........", "........"},   // middle dot
    {"........", "#######.", "##ooo##.", "#oo#oo#.", "#oo#oo#.", "####oo#.", "###oo##.", "##oo###.",
     "##oo###.", "#######.", "##oo###.", "##oo###.", "#######.", "........", "........", "........"},   // negative '?': a character the font lacks
    {"........", "........", "........", "........", "........", "........", "..##....", ".####..#",
     "##..####", "#....##.", "........", "........", "........", "........", "........", "........"},   // ~
    {"........", ".##..##.", ".##..##.", ".##..##.", ".######.", ".######.", ".##..##.", ".##..##.",
     ".##..##.", ".######.", ".######.", ".##..##.", ".##..##.", ".##..##.", "........", "........"},   // #
    {"........", "...##...", "..####..", ".######.", ".##..##.", ".##.....", ".#####..", "..#####.",
     ".....##.", ".##..##.", ".######.", "..####..", "...##...", "...##...", "........", "........"},   // $
    {"........", "..####..", ".######.", ".##..##.", ".##..##.", ".##.###.", ".##.###.", ".##.###.",
     ".##.###.", ".##.##..", ".##.....", ".##.....", ".######.", "..#####.", "........", "........"},   // @
    {"........", "...##...", "..####..", ".##..##.", ".##..##.", "........", "........", "........",
     "........", "........", "........", "........", "........", "........", "........", "........"},   // ^
    {"........", ".##.....", "..##....", "...##...", "........", "........", "........", "........",
     "........", "........", "........", "........", "........", "........", "........", "........"},   // `
    {"........", "...##...", "...##...", "...##...", "...##...", "...##...", "...##...", "...##...",
     "...##...", "...##...", "...##...", "...##...", "...##...", "...##...", "...##...", "........"},   // |
    {"........", "....##..", "...###..", "...##...", "...##...", "...##...", "..##....", ".##.....",
     "..##....", "...##...", "...##...", "...##...", "...###..", "....##..", "........", "........"},   // {
    {"........", "..##....", "..###...", "...##...", "...##...", "...##...", "....##..", ".....##.",
     "....##..", "...##...", "...##...", "...##...", "..###...", "..##....", "........", "........"},   // }
};
}

std::vector<uint32_t> game_sheet_with_own(const std::vector<uint32_t>& font) {
    std::vector<uint32_t> out(size_t(GAME_FONT_W) * GAME_SHEET_ROWS * GAME_GLYPH_H, 0);
    if (font.size() != size_t(GAME_FONT_W) * GAME_FONT_H) return {};
    std::copy(font.begin(), font.end(), out.begin());
    for (int g = 0; g < GAME_OWN_GLYPHS; g++) {
        const int gx = g * GAME_GLYPH_W, gy = GAME_FONT_H;
        auto body = [&](int x, int y) { return x >= 0 && x < 8 && y >= 0 && y < 16 && OWN[g][y][x] == '#'; };
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 8; x++) {
                bool ring = false;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) ring = ring || body(x + dx, y + dy);
                const bool cut = OWN[g][y][x] == 'o';
                out[size_t(gy + y) * GAME_FONT_W + size_t(gx + x)] = body(x, y) ? 0xffffffffu : ring || cut ? 0xff080808u : 0;
            }
    }
    return out;
}

std::string game_plain(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 0x80) { o += char(c); i++; continue; }
        // one UTF-8 sequence
        size_t n = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2;
        uint32_t cp = c & (n == 2 ? 0x1f : n == 3 ? 0x0f : 0x07);
        for (size_t k = 1; k < n && i + k < s.size(); k++) cp = cp << 6 | ((unsigned char)s[i + k] & 0x3f);
        const std::string seq = s.substr(i, n);
        i += n;
        if (cp == 0x2026) { o += "..."; continue; }
        if (cp == 0xA9) { o += "(C)"; continue; }
        if (cp == 0x2013 || cp == 0x2014 || cp == 0x2212) { o += '-'; continue; }
        if (cp == 0x2018 || cp == 0x2019) { o += '\''; continue; }
        if (cp == 0x201C || cp == 0x201D) { o += '"'; continue; }
        if (cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7) {   // Latin-1 letters without their accents
            static const char base[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            o += base[cp - 0xC0];
            continue;
        }
        o += seq;   // the font's own mapping (◀ ▶ ↑ ↓ ·) or a space
    }
    return o;
}

} // namespace ui
