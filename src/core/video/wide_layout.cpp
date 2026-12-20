// Plain widescreen's one rule for the 2D (our code). TECHNICAL.md 11.
#include "wide_layout.h"
#include <algorithm>
#include <cstddef>

namespace m3 {

bool cover_sides(uint32_t* layer, int layer_w) {
    if (layer_w <= 496) return false;
    const int xoff = (layer_w - 496) / 2;
    size_t holes = 0;
    for (int y = 0; y < 384; y++) {
        const uint32_t* row = layer + size_t(y) * layer_w + xoff;
        for (int x = 0; x < 496; x++) holes += row[x] == 0;
        if (holes > 496 * 384 / 100) return false;   // 99% covered
    }
    for (int y = 0; y < 384; y++) {
        uint32_t* row = layer + size_t(y) * layer_w;
        // sides the tile generator has made already (picture_sides) are kept
        if (!row[0] && !row[xoff - 1]) std::fill(row, row + xoff, row[xoff]);
        if (!row[layer_w - 1] && !row[xoff + 496]) std::fill(row + xoff + 496, row + layer_w, row[xoff + 495]);
    }
    return true;
}

} // namespace m3
