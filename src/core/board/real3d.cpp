// Real3D texture uploads (see real3d.h).
#include "real3d.h"
#include <cstdio>

namespace m3 {

namespace {
// Order of the texels inside an uploaded 8x8 block of 16-bit texels: the
// block is stored as 2x2-texel quads, rows interleaved (hardware layout).
// index = position in the block (row-major) -> word in the data
uint8_t order16[64];
uint8_t order8[32];
struct InitOrders {
    InitOrders() {
        // 16-bit: block word k holds texel (x, y) with
        // x = (k&1) | ((k>>2)&1)<<1 | ((k>>4)&1)<<2 ... built from the
        // hardware's nesting: pairs in x, pairs in y, then x again
        static const uint8_t t16[64] = {
            0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15,
            16, 17, 20, 21, 24, 25, 28, 29, 18, 19, 22, 23, 26, 27, 30, 31,
            32, 33, 36, 37, 40, 41, 44, 45, 34, 35, 38, 39, 42, 43, 46, 47,
            48, 49, 52, 53, 56, 57, 60, 61, 50, 51, 54, 55, 58, 59, 62, 63};
        static const uint8_t t8[32] = {
            1, 3, 5, 7, 0, 2, 4, 6, 9, 11, 13, 15, 8, 10, 12, 14,
            17, 19, 21, 23, 16, 18, 20, 22, 25, 27, 29, 31, 24, 26, 28, 30};
        for (int i = 0; i < 64; i++) order16[i] = t16[i];
        for (int i = 0; i < 32; i++) order8[i] = t8[i];
    }
} init_orders;

// where each smaller mipmap lives on the sheet, and the divider of its origin
const int mip_x[9] = {1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040, 2044};
const int mip_y[9] = {512, 768, 896, 960, 992, 1008, 1016, 1020, 1022};
}

void Real3D::mark(int page, int x, int y, int w, int h) {
    for (int cy = y / 32; cy <= (y + h - 1) / 32 && cy < 32; cy++)
        for (int cx = x / 32; cx <= (x + w - 1) / 32 && cx < 64; cx++)
            tex_dirty[page * 2048 + cy * 64 + cx] = 1;
}

void Real3D::write16(int xpos, int ypos, int w, int h, int page, const uint16_t* data) {
    // data words are the Real3D's 32-bit words split in host order: the
    // 16-bit texel pairs are swapped (index ^ 1)
    for (int y = ypos; y < ypos + h; y += 8)
        for (int x = xpos; x < xpos + w; x += 8) {
            if (y + 8 > 1024 || x + 8 > 2048) { data += 64; continue; }
            uint16_t* t = &texture_ram[page][y * 2048 + x];
            for (int b = 0; b < 64; b++)
                t[(b >> 3) * 2048 + (b & 7)] = data[order16[b ^ 1]];
            data += 64;
        }
    mark(page, xpos, ypos, w, h);
}

void Real3D::write8(int xpos, int ypos, int w, int h, int page, bool upper, bool lower, const uint16_t* data) {
    for (int y = ypos; y < ypos + h; y += 8)
        for (int x = xpos; x < xpos + w; x += 8) {
            if (y + 8 > 1024 || x + 8 > 2048) { data += 32; continue; }
            uint16_t* t = &texture_ram[page][y * 2048 + x];
            for (int b = 0; b < 32; b++) {
                uint16_t d = data[order8[b]];
                uint16_t* p = t + (b >> 2) * 2048 + (b & 3) * 2;
                uint8_t first = uint8_t(d >> 8), second = uint8_t(d);
                if (upper) { p[0] = uint16_t((p[0] & 0xff) | (first << 8)); p[1] = uint16_t((p[1] & 0xff) | (second << 8)); }
                if (lower) { p[0] = uint16_t((p[0] & 0xff00) | first); p[1] = uint16_t((p[1] & 0xff00) | second); }
            }
            data += 32;
        }
    mark(page, xpos, ypos, w, h);
}

// Texture header: bits 0-5 x/32, 7-11 y/32, 14-16 log2(width/32),
// 17-19 log2(height/32), 20 page, 21 8-bit to low byte, 22 8-bit to high
// byte, 23 16-bit texels, 24-31 type (0 with mipmaps, 1 without, 2 only
// the mipmaps, 0x80 a table we ignore).
void Real3D::upload_texture(uint32_t header, const uint32_t* data32) {
    const uint16_t* data = reinterpret_cast<const uint16_t*>(data32);
    int width = 32 << ((header >> 14) & 7);
    int height = 32 << ((header >> 17) & 7);
    int xpos = (header & 0x3f) * 32;
    int ypos = ((header >> 7) & 0x1f) * 32;
    int page = (header >> 20) & 1;
    bool bit16 = (header >> 23) & 1;
    bool upper = (header >> 22) & 1, lower = (header >> 21) & 1;
    texture_uploads++;
    auto put = [&](int x, int y, int w, int h) {
        if (bit16) write16(x, y, w, h, page, data);
        else write8(x, y, w, h, page, upper, lower, data);
        data += (w * h * (bit16 ? 2 : 1)) / 2; // 16-bit units
    };
    switch (header >> 24) {
    case 0x00: case 0x02: {
        int x = xpos, y = ypos, w = width, h = height, mip = 0;
        if ((header >> 24) == 2) {
            x = mip_x[0] + xpos / 2; y = mip_y[0] + ypos / 2; w /= 2; h /= 2; mip = 1;
        }
        while (w >= 8 && h >= 8) {
            put(x, y, w, h);
            w /= 2; h /= 2;
            if (mip >= 9) break;
            x = mip_x[mip] + (xpos >> (mip + 1));
            y = mip_y[mip] + (ypos >> (mip + 1));
            mip++;
        }
        break;
    }
    case 0x01: put(xpos, ypos, width, height); break;
    case 0x80: break;
    default:
        fprintf(stderr, "real3d: unknown texture type %08x\n", header);
        break;
    }
}

void Real3D::flush_texture_fifo() {
    uint32_t i = 0;
    while (i + 1 < texture_fifo_pos) {
        uint32_t len = texture_fifo[i] / 2 + 2;
        upload_texture(texture_fifo[i + 1], &texture_fifo[i + 2]);
        i += len;
    }
    texture_fifo_pos = 0;
}

Real3D Real3D::scene_copy() {
    Real3D r;
    for (auto& t : r.texture_ram) std::vector<uint16_t>().swap(t);
    std::vector<uint32_t>().swap(r.texture_fifo);
    std::vector<uint8_t>().swap(r.tex_dirty);
    for (auto& v : r.stamps) std::fill(v.begin(), v.end(), 0u);   // none held: the first refresh copies all
    return r;
}

size_t Real3D::refresh_from(Real3D& live) {
    std::vector<uint32_t>* mine[MEMS] = {&culling_ram, &display_list_ram, &polygon_ram};
    const std::vector<uint32_t>* theirs[MEMS] = {&live.culling_ram, &live.display_list_ram, &live.polygon_ram};
    size_t bytes = 0;
    for (int m = 0; m < MEMS; m++) {
        auto& have = stamps[m];
        const auto& now = live.stamps[m];
        for (size_t p = 0; p < now.size(); p++) {
            if (have[p] == now[p]) continue;
            const size_t w = p << PAGE_SHIFT;
            std::copy_n(theirs[m]->data() + w, size_t(1) << PAGE_SHIFT, mine[m]->data() + w);
            have[p] = now[p];
            bytes += size_t(4) << PAGE_SHIFT;
        }
    }
    step = live.step;
    light_past_white = live.light_past_white;
    shrunk_normals = live.shrunk_normals;
    graded_contour = live.graded_contour;
    units_per_metre = live.units_per_metre;
    vrom = live.vrom;
    vrom_words = live.vrom_words;
    frames = live.frames;
    live.stamp++;   // later writes differ from every copy made so far
    return bytes;
}

} // namespace m3
