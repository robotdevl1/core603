// The game's 8x16 font cut from the tile RAM (see game_font.h). Our code.
#include "game_font.h"
#include "../board/model3.h"

namespace ui {

namespace {
// character c's two halves: the 4-bit tile word 0x1e00 | (c + 0x60), the
// bottom half with bit 15 set; a word's pattern is (t << 1) | (t >> 15),
// 32 bytes a pattern, a row a little-endian word, pixel x in bits 28 - 4x
constexpr uint16_t FONT_BANK = 0x1e00;
int index_at(const std::vector<uint8_t>& ch, uint16_t t, int x, int y) {
    const uint32_t pat = ((uint32_t(t) << 1) & 0x7ffe) | (t >> 15);
    const size_t o = (size_t(pat) * 32 + size_t(y) * 4) & 0xfffff;
    const uint32_t v = uint32_t(ch[o]) | uint32_t(ch[o + 1]) << 8 | uint32_t(ch[o + 2]) << 16 | uint32_t(ch[o + 3]) << 24;
    return int(v >> (28 - 4 * x)) & 15;
}
}

bool make_game_font(const m3::Model3& b, std::vector<uint32_t>& rgba) {
    rgba.assign(size_t(GAME_FONT_W) * GAME_FONT_H, 0);
    int body_A = 0, other = 0, space = 0;
    for (int c = 0x20; c < 0x80; c++) {
        const int gx = ((c - 0x20) % GAME_FONT_COLS) * GAME_GLYPH_W, gy = ((c - 0x20) / GAME_FONT_COLS) * GAME_GLYPH_H;
        const uint16_t t = uint16_t(FONT_BANK | ((c + 0x60) & 0xff));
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

uint8_t game_font_code(uint32_t cp) {
    switch (cp) {
    case '-': return '&';
    case '&': return '{';
    case '_': return '-';
    case 0x25C0: case 0x25C4: return '}';
    case 0x25B6: case 0x25BA: return '~';
    case 0xD7: return '*';
    case '#': case '$': case '%': case '@': case '^': case '`': case '|': case '{': case '}': case '~': return ' ';
    }
    return cp >= 0x20 && cp < 0x7f ? uint8_t(cp) : uint8_t(' ');
}

} // namespace ui
