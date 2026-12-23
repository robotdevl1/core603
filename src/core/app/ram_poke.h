// M3_RAM_POKE (debug, the window and headless): "F,ADDR,VALUE[,ADDR,VALUE..][;F,...]", hex addresses and
// 16-bit values written into main RAM at frame F (a race made short, say).
#pragma once
#include "core/board/model3.h"
#include <cstdlib>
#include <vector>

namespace app {

inline void ram_poke(m3::Model3& board) {
    static const std::vector<std::vector<uint32_t>> groups = [] {   // read once
        std::vector<std::vector<uint32_t>> g;
        const char* q = getenv("M3_RAM_POKE");
        if (!q) return g;
        g.emplace_back();
        while (*q) {
            char* e; g.back().push_back(uint32_t(strtoul(q, &e, g.back().empty() ? 10 : 16)));
            if (e == q) break;
            if (*e == ';') g.emplace_back();
            q = *e == ',' || *e == ';' ? e + 1 : e;
        }
        return g;
    }();
    for (const auto& v : groups)
        if (!v.empty() && board.frame == v[0])
            for (size_t i = 1; i + 1 < v.size(); i += 2)
                if (v[i] + 1 < board.ram.size()) { board.ram[v[i]] = uint8_t(v[i + 1] >> 8); board.ram[v[i] + 1] = uint8_t(v[i + 1]); }
}

}
