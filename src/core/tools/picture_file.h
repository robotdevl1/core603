// --dump-3d / --from-3d (cab603_headless): the memories the picture is made
// from (Real3D and tile generator), so the renderer can be tried again on one
// frame without running the game to it. Files are local test data (made from
// the ROMs: never shared). Our code (MIT).
#pragma once
#include "../board/model3.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace m3 {
namespace picture_file {
template <class T> void put(FILE* f, const std::vector<T>& v) { fwrite(v.data(), sizeof(T), v.size(), f); }
template <class T> bool get(FILE* f, std::vector<T>& v) { return fread(v.data(), sizeof(T), v.size(), f) == v.size(); }
template <class T> void put1(FILE* f, const T& v) { fwrite(&v, sizeof v, 1, f); }
template <class T> bool get1(FILE* f, T& v) { return fread(&v, sizeof v, 1, f) == 1; }
constexpr uint32_t MAGIC = 0x33503244; // "D2P3"
} // namespace picture_file

inline void dump_picture(const Model3& b, const std::string& path) {
    using namespace picture_file;
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    const Real3D& r = b.real3d;
    put1(f, MAGIC);
    put(f, r.culling_ram); put(f, r.display_list_ram); put(f, r.polygon_ram);
    put(f, r.texture_ram[0]); put(f, r.texture_ram[1]);
    put(f, b.char_ram); put(f, b.tile_ram); put(f, b.palette_ram);
    put1(f, b.vid_reg0); put1(f, b.layer_priority); put1(f, b.layer_mod1); put1(f, b.layer_mod2);
    put1(f, b.layer_scroll);
    fclose(f);
}

inline bool load_picture(Model3& b, const std::string& path) {
    using namespace picture_file;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    Real3D& r = b.real3d;
    uint32_t magic = 0;
    bool ok = get1(f, magic) && magic == MAGIC && get(f, r.culling_ram) && get(f, r.display_list_ram) &&
              get(f, r.polygon_ram) && get(f, r.texture_ram[0]) && get(f, r.texture_ram[1]) && get(f, b.char_ram) &&
              get(f, b.tile_ram) && get(f, b.palette_ram) && get1(f, b.vid_reg0) && get1(f, b.layer_priority) &&
              get1(f, b.layer_mod1) && get1(f, b.layer_mod2) && get1(f, b.layer_scroll);
    fclose(f);
    std::fill(r.tex_dirty.begin(), r.tex_dirty.end(), 1);
    return ok;
}
} // namespace m3
