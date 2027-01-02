// Tile generator drawing (see tilegen.h).
//
// Every tile generator memory is read as little-endian 32-bit words at its
// natural address (the game writes them byte-reversed):
//   palette entry n: le32(palette + 4n): bits 0-4 R, 5-9 G, 10-14 B, 15 transparent
//   tilemap: layer L at tile_ram + 0x2000 L; tiles i and i+1 (i even) share
//     the word at 2i: high half = tile i, low half = tile i+1
//   tile value t: pattern ((t << 1) & 0x7ffe) | (t >> 15); colour (t >> 4) & 0x7ff
//     (4-bit, 16-colour banks) or (t >> 8) & 0x7f (8-bit, 256-colour banks)
//   4-bit pattern: 32 bytes, row y = le32 at +4y, pixel x = bits 28-4x..31-4x
//   8-bit pattern (number = pattern >> 1): 64 bytes, row y at +8y, pixels
//     0-3 = bytes of le32(+0) from the top, 4-7 the same of le32(+4)
//   scroll register (le32 at 0x60 + 4L): bit 31 enable, 16-24 Y, 0-8 X, bit 15 line
//     scroll on: then line y's X scroll is le16 at char_ram + 0xF6000 + 2 (0x200 L + y)
//     instead of the register's (plain pixels, wrapping at 512; TECHNICAL.md 4)
//   row stencil: le32 at char_ram + 0xF7000 + 4 y: layers 0/1 use the high
//     half, 2/3 the low half; layer 1 and 3 take the inverse; one bit per 32 pixels,
//     bit 15 = the leftmost column (MAME: bit 0; see TECHNICAL.md 5)
#include <cmath>
#include <unordered_map>
#include "tilegen.h"
#include "../board/model3.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <cstdio>

namespace m3 {

namespace {
inline uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
inline uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

// the palette as RGBA8 (0 = transparent), made once per draw
void make_palette(const uint8_t* pal, std::vector<uint32_t>& out) {
    out.resize(0x8000);
    for (int i = 0; i < 0x8000; i++) {
        uint32_t c = le32(pal + i * 4);
        if (c & 0x8000) { out[i] = 0; continue; }
        uint32_t r = c & 31, g = (c >> 5) & 31, bl = (c >> 10) & 31;
        r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); bl = (bl << 3) | (bl >> 2);
        out[i] = 0xff000000u | (bl << 16) | (g << 8) | r;
    }
}

// A pair of layers' colour offset (docs/TECHNICAL 5 "The tile layers' colour
// offsets"): RR GG BB 00 as the program writes the word, each signed and added to
// the colour; 0x7c (31 of the palette's 5 bits, x 4) takes black to white.
struct ColourOffset {
    int add[3];   // red, green, blue, in 8 bits
    explicit ColourOffset(uint32_t reg) {
        for (int i = 0; i < 3; i++) add[i] = int(int8_t(uint8_t(reg >> (24 - 8 * i)))) * 255 / 124;
    }
    bool any() const { return add[0] || add[1] || add[2]; }
    uint32_t operator()(uint32_t c) const {   // (a transparent pixel, 0, stays so)
        if (!c) return 0;
        auto ch = [&](int i) { return uint32_t(std::clamp(int((c >> (8 * i)) & 0xff) + add[i], 0, 255)) << (8 * i); };
        return (c & 0xff000000u) | ch(0) | ch(1) | ch(2);
    }
};

// A line moved by line scroll, drawn across a wide window with the map's 512
// repeat: a banner that fills most of the map (ROLLING START!!, 456 of 512)
// is a marquee and keeps every copy; a shorter one (THE HEAT IS's words
// sliding in) keeps only the copy nearest the picture's centre, the others
// turned into bg, the layer's background (TECHNICAL.md 11).
void one_copy_unless_marquee(uint32_t* row, int width, int xoff, int lsx, uint32_t bg) {
    uint32_t map[512];
    bool seen[512] = {};
    for (int x = 0; x < width; x++) {
        int s = (lsx + x - xoff) & 0x1ff;
        if (!seen[s]) { seen[s] = true; map[s] = row[x]; }
    }
    for (int s = 0; s < 512; s++) if (!seen[s]) return;
    // the longest run of background round the map
    int gap = 0, gap_end = -1, cur = 0;
    for (int i = 0; i < 1024; i++) {
        if (map[i & 511] == bg) { if (++cur > gap) { gap = std::min(cur, 512); gap_end = i; } }
        else cur = 0;
    }
    if (gap >= 512 || gap < 128) return;   // empty, or a marquee
    const int a = (gap_end + 1) & 511;        // the content: map a .. a + len
    const int len = 512 - gap;
    // copy k's content on the screen starts at x = a + 512k - lsx + xoff
    const double want = width / 2.0 - len / 2.0;
    const int k = int(std::lround((want - (a - lsx + xoff)) / 512.0));
    const int x0 = a + 512 * k - lsx + xoff;
    for (int x = 0; x < width; x++)
        if ((x < x0 || x >= x0 + len) && row[x] != bg) row[x] = bg;
}

// Widescreen: a marquee kept going through the game's resets. ROLLING
// START!!'s lines climb 5 a frame round the map's 512, but at the rolling
// start's camera cut the game puts them back to 0 (453 -> 0, frame 3472 of
// the dome run): in 4:3 the stencil has the banner hidden then, but wide
// (every copy shown, the stencil left out) all the copies jumped ~58 pixels
// on the third pass or so, and that frame, its value equal to the layer's
// own x, the line was not taken as moved and the banner went out (the
// maintainer, 2026-12-11). Per layer and line: the last value, its step,
// and an offset that takes up a jump so the copies go on in step; one frame
// whose value equals the register's keeps a moving line moving.
//
// Its end: after the last pass the game holds the lines' value (453) with
// the stencil hiding the whole line for about a second (3666-3724), then
// turns the line scroll off. Wide, the copies stood still wherever they
// were. Now (the maintainer: "nice if it ended in the centre") a held line
// whose stencil hides it all goes on at its own speed until a copy's art
// is in the middle of the picture (`art`: measured once from the line as
// drawn wide), stops there and stays till the game takes the line down
// (3684-3723; under a step short). The maintainer: the speed must not change (an easing in was
// tried first). Only a line the board once showed whole
// (`centre`: the values while its stencil was all open, 485-510; also the
// fallback target) and only while the board hides it all: a held line the
// board still shows is left as it is.
struct MarqueeTrack {
    int last = -1, step = 0, offset = 0, still = 0;
    int run = 0;       // changes in a row by the same step (+-2)
    bool moving = false;
    bool marquee = false;   // MARQUEE_RUN such changes seen: a marquee (else a slide or a shake, drawn as 4:3)
    int open_first = -1, open_last = -1, centre = -1;   // values while the stencil showed the whole line
    int art = -1;      // the line's art in the map: its middle (the widest gap's opposite), once seen drawn wide
};
MarqueeTrack marquee[4][TileGen::H];

// wrap: the tile map's width as the sides of a wide picture see it: 512
// (the map itself), or 496 (the arcade's picture again, its 16 hidden
// columns skipped)
void draw_layer(const TileSrc& b, const uint32_t* pal32, int layer, uint32_t* rgba, int width, int debug = 0, int wrap = 512,
                uint8_t* moving = nullptr, int* row_lsx = nullptr) {
    // scroll words: layer 0 = le32 of bytes 0x60-0x63, 1 = 0x64, 2 = 0x68, 3 = 0x6C
    uint64_t reg = b.layer_scroll[layer >> 1];
    uint32_t be = (layer & 1) ? uint32_t(reg) : uint32_t(reg >> 32);
    uint32_t data = __builtin_bswap32(be);
    if (!(data & 0x80000000u) && !(debug & 1)) return;
    int sx = data & 0x1ff, sy = (data >> 16) & 0x1ff;
    if (debug & 8) sx = sy = 0;   // debug: the tile map itself (with width 512: all of it)
    if (debug & 16) sx = 0;       // the plane from its left edge, its y scroll kept (draw_plane)
    if (getenv("M3_PRINT_SCROLL")) fprintf(stderr, "layer %d: scroll %08x (x %d, y %d)\n", layer, data, sx, sy);
    bool bit4 = (b.layer_priority & (0x10 << layer)) != 0;
    const uint8_t* tiles = b.tile_ram + layer * 0x2000;
    const uint8_t* chars = b.char_ram;
    const uint8_t* pal = b.palette_ram;
    static const bool mask_mame = getenv("M3_MASK_MAME") != nullptr;
    static const bool print_mask = getenv("M3_PRINT_MASK") != nullptr, print_lines = getenv("M3_PRINT_LINES") != nullptr;   // debug (getenv is slow on Windows / Wine)
    const int xoff = debug & 24 ? 0 : (width - TileGen::W) / 2;

    for (int y = 0; y < TileGen::H; y++) {
        if (print_mask && layer == 0 && (y % 4) == 0)   // debug: the stencil words
            fprintf(stderr, "mask line %d: %08x\n", y, le32(chars + 0xf7000 + 4 * (y & 0x1ff)));
        int ty = (sy + y) & 0x1ff;
        // bit 15 of the scroll register: each line's x scroll comes from the
        // line table (9 bits; the word's bit 15 is set on every line) in
        // place of the register's, wrapping round the map like it
        // (Supermodel's reading, read only; MAME moves lines by twice the
        // value and does not wrap, which puts car select's badge 22 pixels
        // off its box; TECHNICAL.md 11). The table keeps stale values once
        // it is off.
        const bool line_mode = (data & 0x8000) && !(debug & 24);
        int lsx = line_mode ? le16(chars + 0xf6000 + 2 * (layer * 0x200 + y)) & 0x1ff : sx;
        bool rs = lsx != sx;   // moved by its line
        uint32_t m = le32(chars + 0xf7000 + 4 * (y & 0x1ff));
        uint16_t rowmask = uint16_t((layer & 2) ? m : (m >> 16));
        if (layer & 1) rowmask ^= 0xffff;
        if (debug & 2) rowmask = 0xffff;
        if (row_lsx) {   // widescreen, the layer's own drawing: the marquee kept in step (MarqueeTrack)
            MarqueeTrack& m = marquee[layer & 3][y];
            if (!line_mode) m = {};
            else {
                if (lsx != m.last) {
                    const int d = (lsx - m.last) & 0x1ff;
                    // a marquee moves by one step a frame for many frames
                    // (ROLLING START!!: 5); a line that slides and eases
                    // (car select's plates), turns back or shakes (THE HEAT
                    // IS BACK's word landing) is not one: drawn as 4:3,
                    // through its stencil, with no offset (TECHNICAL 11
                    // "Only marquees are drawn whole")
                    // Exactly the step (or 2-3 of them: pictures the window
                    // skipped): car select's plate eases by 5, 5, 5, 5, 4, 4,
                    // 4, 3, which a +-2 match took for a marquee after a few
                    // moves (TECHNICAL 11 "Only marquees are drawn whole")
                    constexpr int MARQUEE_RUN = 12;
                    const int sd = d > 256 ? d - 512 : d, ss = m.step > 256 ? m.step - 512 : m.step;
                    const bool same = m.last >= 0 && ss && sd % ss == 0 && sd / ss >= 1 && sd / ss <= 3;
                    if (same) { if (++m.run >= MARQUEE_RUN) m.marquee = true; }
                    else if (m.marquee && m.moving && m.last >= 0)
                        m.offset = (m.offset + m.last + m.step - lsx) & 0x1ff;   // a jump: the copies go on where they were going
                    else if (m.last >= 0) m.step = d, m.run = 1;
                    m.last = lsx;
                    if (rowmask == 0xffff && rs) {   // the board shows the whole line: where a copy is whole on the screen
                        if (m.open_first < 0) m.open_first = lsx;
                        m.open_last = lsx;
                    } else if (m.open_first >= 0) {
                        m.centre = (m.open_first + (((m.open_last - m.open_first) & 0x1ff) >> 1)) & 0x1ff;
                        m.open_first = m.open_last = -1;
                    }
                } else if (m.marquee && m.moving && m.step && rs && !rowmask && m.centre >= 0) {
                    // held, all hidden: on to the centre, then still. The
                    // centre: the art's middle in the middle of the picture
                    // (or, not yet seen, the stencil's open values, to its
                    // 32-pixel columns)
                    const int target = m.art >= 0 ? (m.art - TileGen::W / 2) & 0x1ff : m.centre;
                    const int at = (lsx + m.offset) & 0x1ff;
                    const bool back = m.step > 256;   // (a line going the other way)
                    const int left = back ? (at - target) & 0x1ff : (target - at) & 0x1ff;
                    // at its own speed throughout (the maintainer: no change of
                    // speed), stopping on the last whole step before the art
                    // is centred (under a step short: no shorter step at the end)
                    const int step = back ? 512 - m.step : m.step;
                    const int go = left >= step ? step : 0;
                    m.offset = (m.offset + (back ? -go : go)) & 0x1ff;
                }
                // (drawn once a game frame, and again for a picture or a new width)
                m.still = rs ? 0 : m.still + 1;
                m.moving = rs || (m.moving && m.still <= 1);
                if (!m.moving) m.offset = 0, m.step = 0, m.run = 0, m.marquee = false;
            }
            rs = m.moving && m.marquee;
            if (rs) lsx = (lsx + m.offset) & 0x1ff;
        }
        // widescreen: a line the line scroll moves (ROLLING START!!, a
        // marquee repeating every 512) is drawn whole, its stencil left out:
        // the stencil's own 512 repeat would cut it into pieces past the
        // 4:3 picture (TECHNICAL.md 11). 4:3 is drawn as the board does.
        if (moving && rs && width > TileGen::W) rowmask = 0xffff;
        if (!rowmask) continue;
        if (moving && rs) moving[y] = 1;
        if (print_lines && (y % 4) == 0)   // debug: the line table's word, used or not
            fprintf(stderr, "layer %d line %d: line x %d%s\n", layer, y, le16(chars + 0xf6000 + 2 * (layer * 0x200 + y)) & 0x1ff, line_mode ? "" : " (off)");
        uint32_t* dst = rgba + y * width;
        const int py = ty & 7;
        // a tile (8 pixels) at a time: its word, pattern row and palette bank once
        for (int dx = 0; dx < width;) {
            int sx_rel = dx - xoff;   // the screen's x (wide: past its sides)
            int run = width - dx;
            if (wrap != 512 && !rs) {
                sx_rel = ((sx_rel % wrap) + wrap) % wrap;
                run = std::min(run, dx < xoff ? xoff - dx : dx < xoff + TileGen::W ? xoff + TileGen::W - dx : run);
            }
            int srcx = (lsx + sx_rel) & 0x1ff;
            run = std::min(run, 8 - (srcx & 7));
            // stencil bit 15 is the leftmost 32-pixel column (MAME has bit 0;
            // Daytona 2's hint panels and their boxes only fit this way,
            // TECHNICAL.md 5). M3_MASK_MAME: MAME's order, for comparison.
            // The columns go with the register's scroll (the race HUD shaken
            // by it keeps its "40" whole) but not with the line scroll (the
            // banner is masked where it is on the screen; TECHNICAL.md 11)
            int mx = (sx + sx_rel) & 0x1ff;
            run = std::min(run, 32 - (mx & 31));
            int col = mx >> 5;
            if (!(rowmask & (1 << (mask_mame ? col : 15 - col)))) { dx += run; continue; }
            int tile_index = (ty >> 3) * 64 + (srcx >> 3);
            uint32_t w = le32(tiles + (tile_index & ~1) * 2);
            uint16_t t = (tile_index & 1) ? uint16_t(w) : uint16_t(w >> 16);
            int pattern = ((t << 1) & 0x7ffe) | (t >> 15);
            if (bit4) {
                uint32_t row = le32(chars + ((pattern * 32 + py * 4) & 0xfffff));
                const uint32_t base = ((t >> 4) & 0x7ff) * 16;
                for (int k = 0, px = srcx & 7; k < run; k++, px++) {
                    uint32_t pen = base + ((row >> (28 - 4 * px)) & 15);
                    uint32_t c = pal32[pen & 0x7fff];
                    if (debug & 4 && !c) {
                        uint32_t raw = le32(pal + (pen * 4 & 0x1ffff));
                        uint32_t r = raw & 31, g = (raw >> 5) & 31, bl = (raw >> 10) & 31;
                        c = 0xff000000u | (((bl << 3) | (bl >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) | ((r << 3) | (r >> 2));
                    }
                    if (c) dst[dx + k] = c;
                }
            } else {
                const uint8_t* rowp = chars + (((pattern >> 1) * 64 + py * 8) & 0xfffff);
                uint32_t row0 = le32(rowp), row1 = le32(rowp + 4);
                const uint32_t base = ((t >> 8) & 0x7f) * 256;
                for (int k = 0, px = srcx & 7; k < run; k++, px++) {
                    uint32_t row = (px & 4) ? row1 : row0;
                    uint32_t pen = base + ((row >> (24 - 8 * (px & 3))) & 0xff);
                    uint32_t c = pal32[pen & 0x7fff];
                    if (debug & 4 && !c) {
                        uint32_t raw = le32(pal + (pen * 4 & 0x1ffff));
                        uint32_t r = raw & 31, g = (raw >> 5) & 31, bl = (raw >> 10) & 31;
                        c = 0xff000000u | (((bl << 3) | (bl >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) | ((r << 3) | (r >> 2));
                    }
                    if (c) dst[dx + k] = c;
                }
            }
            dx += run;
        }
        if (moving && rs && row_lsx) {
            row_lsx[y] = lsx;
            MarqueeTrack& mt = marquee[layer & 3][y];
            if (mt.art == -1 && line_mode && width >= 512) {   // the art's middle, from the row as drawn (every map column in it)
                bool on[512] = {};
                for (int x = 0; x < width; x++) on[(lsx + x - xoff) & 0x1ff] |= dst[x] != 0;
                int best = 0, best_end = -1;   // the widest run of empty columns, round the map
                for (int x = 0, run = 0; x < 1024; x++) {
                    run = on[x & 0x1ff] ? 0 : run + 1;
                    if (run > best && run <= 512) best = run, best_end = x;
                }
                if (best >= 512) mt.art = -2;   // (nothing drawn: not looked at again)
                else if (best > 0) mt.art = (best_end - best / 2 + 256) & 0x1ff;
            }
        }
    }
}
}

TileSrc TileSrc::of(const Model3& b) {
    return {b.char_ram.data(), b.tile_ram.data(), b.palette_ram.data(), b.layer_priority, {b.layer_scroll[0], b.layer_scroll[1]}, 0, {}, {b.layer_mod1, b.layer_mod2}};
}

void TileMem::copy_from(const Model3& b) {
    memcpy(char_ram.data(), b.char_ram.data(), char_ram.size());
    memcpy(tile_ram.data(), b.tile_ram.data(), tile_ram.size());
    memcpy(palette_ram.data(), b.palette_ram.data(), palette_ram.size());
    layer_priority = b.layer_priority;
    layer_scroll[0] = b.layer_scroll[0];
    layer_scroll[1] = b.layer_scroll[1];
    colour_offset[0] = b.layer_mod1;
    colour_offset[1] = b.layer_mod2;
}

namespace {
// the 16 columns just left of the picture (the map's hidden 496-511) against
// the picture's own 16 columns at each edge: mean colour and how much is drawn
bool hidden_columns_odd(const uint32_t* t, int width) {
    const int xoff = (width - TileGen::W) / 2;
    if (xoff < 16) return false;
    struct Acc { double r = 0, g = 0, b = 0; size_t n = 0, all = 0; };
    auto acc = [&](int x0, Acc& a) {
        for (int y = 0; y < TileGen::H; y++)
            for (int x = x0; x < x0 + 16; x++) {
                uint32_t c = t[size_t(y) * width + x];
                a.all++;
                if (!c) continue;
                a.n++; a.r += c & 0xff; a.g += (c >> 8) & 0xff; a.b += (c >> 16) & 0xff;
            }
    };
    Acc hid, edge;
    acc(xoff - 16, hid);
    acc(xoff, edge);
    acc(xoff + TileGen::W - 16, edge);
    double fh = double(hid.n) / double(hid.all), fe = double(edge.n) / double(edge.all);
    if (getenv("M3_PRINT_WRAP"))   // debug
        fprintf(stderr, "hidden %.2f drawn rgb %.0f %.0f %.0f; edges %.2f drawn rgb %.0f %.0f %.0f\n", fh, hid.n ? hid.r / hid.n : 0,
                hid.n ? hid.g / hid.n : 0, hid.n ? hid.b / hid.n : 0, fe, edge.n ? edge.r / edge.n : 0, edge.n ? edge.g / edge.n : 0,
                edge.n ? edge.b / edge.n : 0);
    if (std::abs(fh - fe) > 0.4) return true;
    if (!hid.n || !edge.n) return false;
    double d = std::abs(hid.r / hid.n - edge.r / edge.n) + std::abs(hid.g / hid.n - edge.g / edge.n) + std::abs(hid.b / hid.n - edge.b / edge.n);
    return d > 90;
}
}

namespace {
// A wide layer's sides drawn from the tile map (only 16 columns wider than
// the picture: the sides show the picture's other half). Per line, what joins
// the picture's edge goes on (a background, a pattern); past a run of 32
// pixels of the layer's background (its commonest colour over the picture,
// transparent included) the rest of that side is turned into background:
// words (THE HEAT IS) are not repeated at the sides (TECHNICAL.md 11). trim
// false: a whole picture whose sides were made (picture_sides). Lines the
// line scroll moves (row_lsx >= 0, above layers) go to one_copy_unless_marquee.
void wide_sides(uint32_t* t, int width, const int* row_lsx, bool trim) {
    const int W = TileGen::W, H = TileGen::H, xoff = (width - W) / 2;
    if (xoff <= 0) return;
    // the background: the commonest colour, every 4th pixel each way; runs
    // of one colour counted at once
    thread_local std::unordered_map<uint32_t, int> count;
    count.clear();
    for (int y = 0; y < H; y += 4) {
        const uint32_t* r = t + size_t(y) * width + xoff;
        for (int x = 0; x < W;) {
            uint32_t c = r[x];
            int n = 0;
            while (x < W && r[x] == c) { x += 4; n++; }
            count[c] += n;
        }
    }
    uint32_t bg = 0;
    int best = 0;
    for (auto& [c, n] : count) if (n > best) { best = n; bg = c; }
    const int G = 32;
    for (int y = 0; y < H; y++) {
        uint32_t* row = t + size_t(y) * width;
        if (row_lsx[y] >= 0) {
            if (width >= 512) one_copy_unless_marquee(row, width, xoff, row_lsx[y], bg);
            continue;
        }
        if (!trim) continue;
        auto side = [&](int from, int step, int count) {
            int run = 0;
            // the background already at the picture's own edge counts
            for (int i = 1; i <= G && row[from - step * i] == bg; i++) run++;
            for (int i = 0; i < count; i++) {
                uint32_t& p = row[from + step * i];
                if (run >= G) { p = bg; continue; }
                run = p == bg ? run + 1 : 0;
            }
        };
        side(xoff - 1, -1, xoff);
        side(xoff + W, 1, width - xoff - W);
    }
}

// A flat coloured bar that runs off a picture's edge (Get Bass's area card:
// AREA 1 LODGE, CLEAR WEIGHT over a photograph, one layer) goes on out to the
// side as it is at the edge; mirrored, the words on it came out backwards.
// Such a bar: at least BAR_LINES lines in a row whose BAR_RUN pixels at the
// edge are all near one strong colour (near: the bar may be dithered).
// true: there was one.
bool extend_bars(uint32_t* t, int width) {
    constexpr int BAR_RUN = 12, BAR_LINES = 16, NEAR = 24;
    const int W = TileGen::W, H = TileGen::H, xoff = (width - W) / 2;
    auto ch = [](uint32_t c, int i) { return int((c >> (8 * i)) & 0xff); };
    auto near = [&](uint32_t a, uint32_t b) {
        return std::abs(ch(a, 0) - ch(b, 0)) <= NEAR && std::abs(ch(a, 1) - ch(b, 1)) <= NEAR && std::abs(ch(a, 2) - ch(b, 2)) <= NEAR;
    };
    auto strong = [&](uint32_t c) {
        return std::max({ch(c, 0), ch(c, 1), ch(c, 2)}) - std::min({ch(c, 0), ch(c, 1), ch(c, 2)}) >= 0x60;
    };
    bool found = false;
    for (int side = 0; side < 2; side++) {
        const int edge = side ? xoff + W - 1 : xoff, in = side ? -1 : 1;
        auto flat = [&](int y, uint32_t c) {
            const uint32_t* e = t + size_t(y) * width + edge;
            for (int k = 0; k < BAR_RUN; k++) if (!near(e[in * k], c)) return false;
            return true;
        };
        for (int y = 0; y < H;) {
            const uint32_t c = t[size_t(y) * width + edge];
            int end = y;
            if (strong(c)) while (end < H && flat(end, c)) end++;
            if (end - y >= BAR_LINES) {
                found = true;
                for (int yy = y; yy < end; yy++) {
                    uint32_t* e = t + size_t(yy) * width + edge;
                    for (int d = 1; d <= xoff; d++) {   // the run mirrored to and fro: a dither goes on
                        const int m = (d - 1) % (2 * BAR_RUN);
                        e[-in * d] = e[in * (m < BAR_RUN ? m : 2 * BAR_RUN - 1 - m)];
                    }
                }
            }
            y = std::max(end, y + 1);
        }
    }
    return found;
}

// A layer that is a whole picture (drawn over 99% of the 496x384, e.g.
// GENTLEMEN START YOUR ENGINES: flames, a chequered band and words in one
// layer): its sides made from it (TECHNICAL.md 11). A line whose two
// commonest light colours each cover 3% of it is in a chequered band (the
// lighter and darker squares; the shade changes down the band). Which of
// the two each place of a 32x32 cell holds is voted over the band's lines
// (every 32 lines, every 32 pixels), which outvotes the words over it; the
// chequer then goes on out to the sides in each line's own two colours,
// seamlessly. Other lines (flames, plain bands) are mirrored at the edges.
constexpr size_t PHOTO_COLOURS = 2000;   // Daytona 2 <= 353, Scud's car select (sky, globe) ~1200, its course photo 2438 (TECHNICAL 11)
constexpr size_t CARD_COLOURS = 700;     // words and bars over a photograph: Get Bass's area cards 871-1070, GENTLEMEN 506
bool picture_sides(uint32_t* t, int width) {
    const int W = TileGen::W, H = TileGen::H, xoff = (width - W) / 2;
    if (xoff <= 0) return false;
    size_t holes = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) holes += t[size_t(y) * width + xoff + x] == 0;
    if (holes > size_t(W) * H / 100) return false;
    auto pic = [&](int y) { return t + size_t(y) * width + xoff; };
    size_t colours = 0;
    {   // a photograph (Scud Race's select backgrounds): many colours; every
        // line mirrored at the edges (no chequer, no plain margins in it)
        std::vector<uint32_t> all(t, t + size_t(width) * H);
        std::sort(all.begin(), all.end());
        colours = size_t(std::unique(all.begin(), all.end()) - all.begin());
        if (getenv("M3_PRINT_SIDES")) fprintf(stderr, "sides: %zu colours\n", colours);
        if (colours >= PHOTO_COLOURS) {
            for (int y = 0; y < H; y++) {
                uint32_t* row = t + size_t(y) * width;
                const uint32_t* p = pic(y);
                for (int d = 1; d <= xoff; d++) {
                    int m = (d - 1) % (2 * W);
                    if (m >= W) m = 2 * W - 1 - m;
                    row[xoff - d] = p[m];
                    row[xoff + W - 1 + d] = p[W - 1 - m];
                }
            }
            extend_bars(t, width);
            return true;
        }
    }
    auto light = [](uint32_t c) { return (c & 0xff) >= 0xc0 && ((c >> 8) & 0xff) >= 0xc0 && ((c >> 16) & 0xff) >= 0xc0; };
    auto sum = [](uint32_t c) { return (c & 0xff) + ((c >> 8) & 0xff) + ((c >> 16) & 0xff); };
    // per line: its lighter and darker chequer colours (0, 0: not in a band)
    std::vector<std::array<uint32_t, 2>> pair(H, {0u, 0u});
    std::vector<uint32_t> c;
    for (int y = 0; y < H; y++) {
        c.clear();
        for (int x = 0; x < W; x++) if (light(pic(y)[x])) c.push_back(pic(y)[x]);
        std::sort(c.begin(), c.end());
        uint32_t c1 = 0, c2 = 0;
        size_t n1 = 0, n2 = 0;
        for (size_t k = 0; k < c.size();) {
            size_t e = k;
            while (e < c.size() && c[e] == c[k]) e++;
            if (e - k > n1) { c2 = c1; n2 = n1; c1 = c[k]; n1 = e - k; }
            else if (e - k > n2) { c2 = c[k]; n2 = e - k; }
            k = e;
        }
        if (n2 >= size_t(W) * 3 / 100) pair[size_t(y)] = sum(c1) >= sum(c2) ? std::array<uint32_t, 2>{c1, c2} : std::array<uint32_t, 2>{c2, c1};
    }
    auto in_band = [&](int y) { return pair[size_t(y)][0] != 0; };
    // a chequered band is many lines (gaps of up to 2 where words cover it):
    // a few stray lines are something else (the flames' white base on some
    // frames: bug 21, a chequer strip flickering at the sides)
    auto drop_strays = [&] {
        constexpr int GAP = 2, MIN_LINES = 16;
        for (int y = 0; y < H;) {
            if (!in_band(y)) { y++; continue; }
            int end = y, n = 0;
            for (int k = y; k < H && k <= end + GAP + 1; k++)
                if (in_band(k)) { end = k; n++; }
            if (n < MIN_LINES)
                for (int k = y; k <= end; k++) pair[size_t(k)] = {0u, 0u};
            y = end + 1;
        }
    };
    drop_strays();
    // the shades step down the band a few lines at a time: a line whose two
    // colours no band line within two lines shares has words' colours in
    // them, and takes a neighbour's
    {
        std::vector<std::array<uint32_t, 2>> fixed = pair;
        for (int y = 0; y < H; y++) {
            if (!in_band(y)) continue;
            bool shared = false;
            int near = -1;
            for (int dy : {-1, 1, -2, 2}) {
                int yy = y + dy;
                if (yy < 0 || yy >= H || !in_band(yy)) continue;
                if (pair[size_t(yy)] == pair[size_t(y)]) shared = true;
                else if (near < 0) near = yy;
            }
            if (!shared && near >= 0) fixed[size_t(y)] = pair[size_t(near)];
        }
        pair = fixed;
    }
    // the cell: lighter (vote > 0) or darker at each place; its size (the
    // chequer's repeat) the one whose votes agree best
    constexpr int PMAX = 64;
    static thread_local int vote[PMAX][PMAX];
    int P = 0;
    double agree_best = -1;
    for (int cand : {16, 24, 32, 48, 64}) {
        const int N = W / cand;
        for (int a = 0; a < cand; a++) std::fill(vote[a], vote[a] + cand, 0);
        long votes = 0;
        for (int y = 0; y < H; y++) {
            if (!in_band(y)) continue;
            for (int x = 0; x < N * cand; x++) {
                uint32_t v = pic(y)[x];
                int k = v == pair[size_t(y)][0] ? 1 : v == pair[size_t(y)][1] ? -1 : 0;
                vote[y % cand][x % cand] += k;
                votes += k != 0;
            }
        }
        long sure = 0;
        for (int a = 0; a < cand; a++) for (int b = 0; b < cand; b++) sure += std::abs(vote[a][b]);
        double agree = votes ? double(sure) / double(votes) : 0;
        if (getenv("M3_PRINT_SIDES")) fprintf(stderr, "sides: repeat %d agrees %.2f\n", cand, agree);   // debug
        if (agree > agree_best) { agree_best = agree; P = cand; }
    }
    bool chequer = agree_best >= 0.5;   // a true repeat agrees >= 0.79
    {   // the votes again for the size chosen
        const int N = W / P;
        for (int a = 0; a < P; a++) std::fill(vote[a], vote[a] + P, 0);
        for (int y = 0; y < H; y++) {
            if (!in_band(y)) continue;
            for (int x = 0; x < N * P; x++) {
                uint32_t v = pic(y)[x];
                vote[y % P][x % P] += v == pair[size_t(y)][0] ? 1 : v == pair[size_t(y)][1] ? -1 : 0;
            }
        }
    }
    // a true chequer (squares half the repeat) at the offset that fits the
    // votes best, when it fits most of them: no specks where votes were close
    {
        const int Q = P / 2;
        long best = -1;
        int bx = 0, by = 0, bs = 1;
        long total = 0;
        for (int a = 0; a < P; a++) for (int b = 0; b < P; b++) total += std::abs(vote[a][b]);
        for (int oy = 0; oy < Q; oy++)
            for (int ox = 0; ox < Q; ox++)
                for (int sg : {1, -1}) {
                    long fit = 0;
                    for (int a = 0; a < P; a++)
                        for (int b = 0; b < P; b++) {
                            int lighter = ((((a + oy) / Q) + ((b + ox) / Q)) & 1) ? -sg : sg;
                            fit += lighter * vote[a][b];
                        }
                    if (fit > best) { best = fit; bx = ox; by = oy; bs = sg; }
                }
        if (getenv("M3_PRINT_SIDES")) fprintf(stderr, "sides: chequer fits %ld of %ld\n", best, total);   // debug
        // no true chequer near the votes: there is none in this picture (the
        // pale clouds of Get Bass's area cards: 10-17% fit, and CAPE's few
        // light pixels agree by chance)
        if (best * 2 < total) chequer = false;
        if (!chequer) std::fill(pair.begin(), pair.end(), std::array<uint32_t, 2>{0u, 0u});
        if (total && best * 10 >= total * 7)
            for (int a = 0; a < P; a++)
                for (int b = 0; b < P; b++) vote[a][b] = ((((a + by) / Q) + ((b + bx) / Q)) & 1) ? -bs : bs;
    }
    // every line against the chequer at its own edges (the cell's width each
    // side): in the band when 70% of its light pixels there are foretold,
    // with its own colours or, beside the band (words over all its
    // chequer), the nearest band line's. Lines too covered to tell keep
    // what they had.
    {
        std::vector<std::array<uint32_t, 2>> judged = pair;
        for (int y = 0; y < H; y++) {
            std::array<uint32_t, 2> two = pair[size_t(y)];
            for (int dy = 1; dy <= 24 && !two[0]; dy++)
                for (int yy : {y - dy, y + dy})
                    if (yy >= 0 && yy < H && in_band(yy)) { two = pair[size_t(yy)]; break; }
            if (!two[0]) continue;
            int lit = 0, hit = 0;
            for (int x = 0; x < W; x++) {
                if (x >= P && x < W - P) continue;
                uint32_t v = pic(y)[x];
                if (!light(v)) continue;
                lit++;
                hit += v == two[vote[y % P][x % P] > 0 ? 0 : 1];
            }
            if (lit < P / 2) continue;
            judged[size_t(y)] = hit * 10 >= lit * 7 ? two : std::array<uint32_t, 2>{0u, 0u};
        }
        pair = judged;
        drop_strays();
        // a few lines left out with the band above and below them are in it (the
        // white outline along a word's top, a soft line between two rows of
        // squares): the nearest band line's colours, or they are a plain line
        // across both sides
        constexpr int HOLE = 8;
        for (int y = 1, last = in_band(0) ? 0 : -1; y < H; y++) {
            if (!in_band(y)) continue;
            if (last >= 0 && y - last > 1 && y - last - 1 <= HOLE) {
                const auto above = pair[size_t(last)], below = pair[size_t(y)];
                for (int k = last + 1; k < y; k++) pair[size_t(k)] = k - last <= y - k ? above : below;
            }
            last = y;
        }
    }
    // the colour over half the cell's width at a line's edge (0: none);
    // good to fill with when light, or when it is nearly all of it (a black
    // background)
    auto edge_share = [&](int y, int side, uint32_t c) {
        int n = 0;
        for (int k = 0; k < P; k++) n += pic(y)[side ? W - 1 - k : k] == c;
        return n;
    };
    auto grey = [](uint32_t c) {   // all three channels within 0x20: a word's outline or its edge
        int r = c & 0xff, g = (c >> 8) & 0xff, b = (c >> 16) & 0xff;
        return std::max({r, g, b}) - std::min({r, g, b}) <= 0x20;
    };
    auto good_fill = [&](int y, int side, uint32_t c) { return c && (light(c) || edge_share(y, side, c) * 10 >= P * 9); };
    auto edge_fill = [&](int y, int side) {
        uint32_t e[PMAX];
        for (int k = 0; k < P; k++) e[k] = pic(y)[side ? W - 1 - k : k];
        std::sort(e, e + P);
        int run = 0;
        for (int k = 0; k < P; k++) {
            run = k && e[k] == e[k - 1] ? run + 1 : 1;
            if (2 * run >= P) return e[k];
        }
        return 0u;
    };
    for (int y = 0; y < H; y++) {
        uint32_t* row = t + size_t(y) * width;
        const uint32_t* p = pic(y);
        // not chequer: one colour over half the edge's strip (a plain margin
        // with the words' ends in it) fills that side; else it is mirrored
        // (a light one: a grey or black one is a word's outline, and a light
        // fill within 8 lines is taken instead; a coloured one, such as a
        // flame's blue, is not: it is mirrored)
        uint32_t fill[2] = {0, 0};
        if (!in_band(y))
            for (int side = 0; side < 2; side++) {
                fill[side] = edge_fill(y, side);
                bool ok = good_fill(y, side, fill[side]);
                for (int dy = 1; dy <= 8 && fill[side] && !ok && grey(fill[side]); dy++)
                    for (int yy : {y - dy, y + dy})
                        if (yy >= 0 && yy < H && !in_band(yy) && good_fill(yy, side, edge_fill(yy, side))) {
                            fill[side] = edge_fill(yy, side); ok = true; break;
                        }
                if (!ok) fill[side] = 0;
            }
        // no light fill beside the band (the words' tops and bottoms): its chequer
        std::array<uint32_t, 2> two = pair[size_t(y)];
        if (!in_band(y) && (!fill[0] || !fill[1]))
            for (int dy = 1; dy <= 8 && !two[0]; dy++)
                for (int yy : {y - dy, y + dy})
                    if (yy >= 0 && yy < H && in_band(yy)) { two = pair[size_t(yy)]; break; }
        for (int d = 1; d <= xoff; d++) {   // d pixels out from each edge
            uint32_t l, r;
            if (two[0]) {
                l = two[vote[y % P][((-d) % P + P) % P] > 0 ? 0 : 1];
                r = two[vote[y % P][(W - 1 + d) % P] > 0 ? 0 : 1];
            } else {
                int m = (d - 1) % (2 * W);
                if (m >= W) m = 2 * W - 1 - m;
                l = fill[0] ? fill[0] : p[m];
                r = fill[1] ? fill[1] : p[W - 1 - m];
            }
            row[xoff - d] = l;
            row[xoff + W - 1 + d] = r;
        }
    }
    // a card of words and bars over a photograph (Get Bass's area cards): the
    // photograph alone mirrored, no light fills (streaks in its clouds), and
    // not so far in that the words come round backwards (21:9)
    if (!chequer && colours >= CARD_COLOURS && extend_bars(t, width)) {
        constexpr int REACH = 88;   // the columns beside the cards' words and bars (their last ends 89 from the edge)
        for (int y = 0; y < H; y++) {
            uint32_t* row = t + size_t(y) * width;
            const uint32_t* p = pic(y);
            for (int d = 1; d <= xoff; d++) {
                int m = (d - 1) % (2 * REACH);
                if (m >= REACH) m = 2 * REACH - 1 - m;
                row[xoff - d] = p[m];
                row[xoff + W - 1 + d] = p[W - 1 - m];
            }
        }
        extend_bars(t, width);
    }
    if (getenv("M3_PRINT_SIDES")) {   // debug
        for (int y = 0; y < H; y++) fputc(in_band(y) ? '#' : '.', stderr);
        fputc('\n', stderr);
    }
    return true;
}

// A photograph over the whole picture whose tile map does not go on with it:
// the hidden columns (496-511) look like it in the mean (hidden_columns_odd
// says no) but do not join it (docs/TECHNICAL 5 "A photograph with a hole
// for its logo, wide"). Its sides are its own edges mirrored, line by line
// only as far in as the hole: a large shape of one flat colour left for the
// logo a layer above draws there, which must not come out beside the picture.
// true: it was one, its sides made. need_hole: only one with such a hole,
// whatever its joins (the hidden columns are known not to go on with it).
bool photo_sides(uint32_t* t, int width, bool need_hole) {
    constexpr int W = TileGen::W, H = TileGen::H, HIDDEN = 16;
    constexpr size_t MIN_COLOURS = 700;
    constexpr int HOLE_RUN = 8, MARGIN = 3, NEAR_LINES = 6, MIN_REACH = 24, BLEND = 16, OUTLINE = 3;
    const int xoff = (width - W) / 2;
    if (xoff < HIDDEN) return false;
    auto pic = [&](int y) { return t + size_t(y) * width + xoff; };
    auto diff = [](uint32_t a, uint32_t b) {
        int d = 0;
        for (int i = 0; i < 3; i++) d += std::abs(int((a >> (8 * i)) & 0xff) - int((b >> (8 * i)) & 0xff));
        return d;
    };
    // the step across each join against the steps beside it, inside the picture
    long join[2] = {0, 0}, inside[2] = {0, 0};
    for (int y = 0; y < H; y++) {
        const uint32_t* p = pic(y);
        join[0] += diff(p[-1], p[0]);
        join[1] += diff(p[W - 1], p[W]);
        for (int k = 0; k < HIDDEN; k++) {
            inside[0] += diff(p[k], p[k + 1]);
            inside[1] += diff(p[W - 1 - k], p[W - 2 - k]);
        }
    }
    auto broken = [&](int s) { return join[s] > 24L * H && join[s] * HIDDEN > 3 * inside[s]; };
    static const bool print = getenv("M3_PRINT_SIDES") != nullptr;   // debug
    if (print) fprintf(stderr, "joins: %ld %ld, inside %ld %ld a line\n", join[0] / H, join[1] / H, inside[0] / HIDDEN / H, inside[1] / HIDDEN / H);
    if (!need_hole && (!broken(0) || !broken(1))) return false;
    thread_local std::unordered_map<uint32_t, int> count;
    count.clear();
    int drawn = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) if (uint32_t c = pic(y)[x]) { count[c]++; drawn++; }
    if (print) fprintf(stderr, "photo: %zu colours, %d drawn\n", count.size(), drawn);
    if (drawn < W * H / 100 * 99 || count.size() < MIN_COLOURS) return false;
    uint32_t hole = 0;
    int most = 0;
    for (auto& [c, n] : count) if (n > most) { most = n; hole = c; }
    if (most < W * H / 20) hole = 0;   // (no such shape)
    if (need_hole && !hole) return false;
    int reaches[2][H], cut_lines[2] = {0, 0};
    for (int side = 0; side < 2; side++) {
        int* reach = reaches[side];
        auto at = [&](int y, int d) { return pic(y)[side ? W - 1 - d : d]; };   // d columns in from the edge
        // still in the lines from the top whose edge has the hole's colour: a white sky, the picture's own
        bool top = true;
        for (int y = 0; y < H; y++) {
            reach[y] = W;
            bool edge = false;
            for (int d = 0, run = 0; hole && d < W; d++) {
                run = at(y, d) == hole ? run + 1 : 0;
                if (run < HOLE_RUN) continue;
                const int from = d - run + 1 - MARGIN;
                edge = from <= 0;
                if (!edge || !top) { reach[y] = from; cut_lines[side]++; }
                break;
            }
            top = top && edge;
        }
    }
    // the lines beside the narrow ones too: the shape's soft outline is not its flat colour
    for (auto& reach : reaches) {
        bool narrow[H];
        for (int y = 0; y < H; y++) narrow[y] = reach[y] < MIN_REACH;
        for (int y = 0; y < H; y++)
            for (int yy = std::max(0, y - OUTLINE); yy <= std::min(H - 1, y + OUTLINE); yy++)
                if (narrow[yy]) reach[y] = std::min(reach[y], MIN_REACH - 1);
    }
    if (need_hole && (cut_lines[0] < H / 8 || cut_lines[1] < H / 8)) return false;
    for (int side = 0; side < 2; side++) {
        const int* reach = reaches[side];
        auto at = [&](int y, int d) { return pic(y)[side ? W - 1 - d : d]; };
        auto beside = [&](int y, int d) {   // the colour d columns out, from line y
            int r = reach[y];   // the nearest of the lines about it: the shape's outline does not tear them
            for (int yy = std::max(0, y - NEAR_LINES); yy <= std::min(H - 1, y + NEAR_LINES); yy++)
                if (reach[yy] >= MIN_REACH) r = std::min(r, reach[yy]);
            const int m = (d - 1) % (2 * r);
            return at(y, m < r ? m : 2 * r - 1 - m);
        };
        for (int y = 0; y < H;) {
            auto row = [&](int yy) { return pic(yy) + (side ? W - 1 : 0); };
            if (reach[y] >= MIN_REACH) {
                for (int d = 1; d <= xoff; d++) row(y)[side ? d : -d] = beside(y, d);
                y++;
                continue;
            }
            // the hole comes (nearly) to the edge on lines y to end: the lines
            // above and below them turned over, one into the other in the middle
            int end = y;
            while (end < H && reach[end] < MIN_REACH) end++;
            int above = 0, below = 0;   // how many good lines there are to turn over
            while (y - 1 - above >= 0 && reach[y - 1 - above] >= MIN_REACH && above < end - y) above++;
            while (end + below < H && reach[end + below] >= MIN_REACH && below < end - y) below++;
            if (!above && !below) return false;
            auto fold = [](int k, int n) { k %= 2 * n; return k < n ? k : 2 * n - 1 - k; };
            for (int yy = y; yy < end; yy++) {
                int t = std::clamp((yy - (y + end) / 2) * 256 / BLEND + 128, 0, 256);   // 0 above's, 256 below's
                if (!above) t = 256;
                if (!below) t = 0;
                const int ya = above ? y - 1 - fold(yy - y, above) : 0, yb = below ? end + fold(end - 1 - yy, below) : 0;
                for (int d = 1; d <= xoff; d++) {
                    const uint32_t a = t < 256 ? beside(ya, d) : 0, b = t > 0 ? beside(yb, d) : 0;
                    uint32_t c = 0xff000000u;
                    for (int i = 0; i < 24; i += 8) c |= (((a >> i) & 0xff) * uint32_t(256 - t) + ((b >> i) & 0xff) * uint32_t(t)) / 256 << i;
                    row(yy)[side ? d : -d] = c;
                }
            }
            y = end;
        }
    }
    return true;
}
}

void TileGen::draw(const TileSrc& b, bool above, uint32_t* rgba, int width, uint8_t* moving_rows) {
    // drawing order (MAME): below the 3D 3, 2, 1, 0; above the 3D 3, 2, 0, 1
    static const int below_order[4] = {3, 2, 1, 0};
    static const int above_order[4] = {3, 2, 0, 1};
    const int* order = above ? above_order : below_order;
    thread_local std::vector<uint32_t> pal32;
    make_palette(b.palette_ram, pal32);
    static const bool no_offset = getenv("M3_NO_COLOUR_OFFSET") != nullptr;   // debug
    const ColourOffset offset[2] = {ColourOffset(no_offset ? 0 : b.colour_offset[0]), ColourOffset(no_offset ? 0 : b.colour_offset[1])};
    bool photo = false;   // photo_sides made a layer's sides: those over it (its logo) show once, not again beside it
    for (int i = 0; i < 4; i++) {
        int layer = order[i];
        // (the sides of a wide picture are made from the plain colours, the offset
        // added last: what they are must not change through a fade)
        const ColourOffset& off = offset[layer >> 1];
        const bool shifted = off.any();
        auto put = [&](const std::vector<uint32_t>& t) {
            if (shifted) { for (size_t i = 0; i < t.size(); i++) if (t[i]) rgba[i] = off(t[i]); }
            else for (size_t i = 0; i < t.size(); i++) if (t[i]) rgba[i] = t[i];
        };
        bool layer_above = (b.layer_priority & (1 << layer)) != 0;
        if (layer_above != above || (b.layers_off & (1 << layer))) continue;
        const bool cut = b.cut.layer == layer;
        auto cut_out = [&](uint32_t* p) {   // the rectangle left out (our course select)
            const int ox = (width - W) / 2;
            for (int y = std::max(0, b.cut.y0); y < std::min(H, b.cut.y1); y++)
                for (int x = std::max(0, b.cut.x0 + ox); x < std::min(width, b.cut.x1 + ox); x++) p[size_t(y) * width + x] = 0;
        };
        if (width <= W && !cut && !shifted) { draw_layer(b, pal32.data(), layer, rgba, width, 0, 512, moving_rows); continue; }
        if (width <= W) {
            thread_local std::vector<uint32_t> t;
            t.assign(size_t(width) * H, 0);
            draw_layer(b, pal32.data(), layer, t.data(), width, 0, 512, moving_rows);
            if (cut) cut_out(t.data());
            put(t);
            continue;
        }
        // widescreen: the sides go on with the tile map, unless its hidden
        // columns (496-511) look nothing like the picture's own edges (the
        // title screen keeps black and magenta there): then the picture
        // again (TECHNICAL.md 11)
        thread_local std::vector<uint32_t> t;
        t.assign(size_t(width) * H, 0);
        int row_lsx[H];
        std::fill(row_lsx, row_lsx + H, -1);
        draw_layer(b, pal32.data(), layer, t.data(), width, 0, 512, moving_rows, row_lsx);
        bool made = false;
        if (hidden_columns_odd(t.data(), width)) {
            thread_local std::vector<uint32_t> first;
            if (moving_rows) first = t;
            made = photo_sides(t.data(), width, true);
            if (made) photo = true;
            else made = picture_sides(t.data(), width);   // a whole picture: its sides made from its edges
            if (!made) {
                std::fill(t.begin(), t.end(), 0u);
                draw_layer(b, pal32.data(), layer, t.data(), width, 0, W);
            }
            // lines moved by line scroll (banners, a marquee) keep the map's
            // own 512 repeat: they go on across the window seamlessly
            if (moving_rows)
                for (int y = 0; y < H; y++)
                    if (moving_rows[y]) std::copy(first.begin() + size_t(y) * width, first.begin() + size_t(y + 1) * width, t.begin() + size_t(y) * width);
        } else if (std::all_of(row_lsx, row_lsx + H, [](int l) { return l < 0; })) {
            made = photo_sides(t.data(), width, false);
            photo = photo || made;
        }
        wide_sides(t.data(), width, row_lsx, !made);
        if (cut) cut_out(t.data());
        if (photo && !made)
            for (int y = 0; y < H; y++) {
                uint32_t* row = t.data() + size_t(y) * width;
                std::fill(row, row + (width - W) / 2, 0u);
                std::fill(row + (width - W) / 2 + W, row + width, 0u);
            }
        put(t);
    }
}

void TileGen::draw_one(const Model3& b, int layer, uint32_t* rgba, int width, int debug) {
    std::vector<uint32_t> pal32;
    make_palette(b.palette_ram.data(), pal32);
    draw_layer(TileSrc::of(b), pal32.data(), layer, rgba, width, debug);
}

void TileGen::draw_plane(const Model3& b, int layer, uint32_t* rgba) {
    std::vector<uint32_t> pal32;
    make_palette(b.palette_ram.data(), pal32);
    draw_layer(TileSrc::of(b), pal32.data(), layer, rgba, 512, 16 | 2);
}

void TileGen::tile_rgba(const Model3& b, int layer, uint16_t t, uint32_t* out) {
    std::vector<uint32_t> pal32;
    make_palette(b.palette_ram.data(), pal32);
    const uint8_t* chars = b.char_ram.data();
    const int pattern = ((t << 1) & 0x7ffe) | (t >> 15);
    if (b.layer_priority & (0x10 << layer)) {   // 4 bits a pixel
        const uint32_t base = ((t >> 4) & 0x7ff) * 16;
        for (int y = 0; y < 8; y++) {
            const uint32_t row = le32(chars + ((pattern * 32 + y * 4) & 0xfffff));
            for (int x = 0; x < 8; x++) out[y * 8 + x] = pal32[(base + ((row >> (28 - 4 * x)) & 15)) & 0x7fff];
        }
    } else {
        const uint32_t base = ((t >> 8) & 0x7f) * 256;
        for (int y = 0; y < 8; y++) {
            const uint8_t* rowp = chars + (((pattern >> 1) * 64 + y * 8) & 0xfffff);
            for (int x = 0; x < 8; x++) {
                const uint32_t row = le32(rowp + (x & 4));
                out[y * 8 + x] = pal32[(base + ((row >> (24 - 8 * (x & 3))) & 0xff)) & 0x7fff];
            }
        }
    }
}

void TileGen::draw_all(const Model3& b, std::vector<uint32_t>& rgba) {
    rgba.assign(W * H, 0xff000000u);
    draw(b, false, rgba.data());
    draw(b, true, rgba.data());
}

} // namespace m3
