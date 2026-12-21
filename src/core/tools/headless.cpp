// cab603_headless: runs a Model 3 game without a window, for tests and for
// comparison with MAME. TECHNICAL.md 6.
//
//   cab603_headless [--data DIR] [--save DIR] [--frames N] [--shot-every K]
//               [--shot F,F,..] [--out DIR] [--trace FROM:COUNT] [--log-io]
//               [--press FRAME-UNTIL:NAME,...] [--rtc EPOCH] [--no-sound] [--wav FILE] [--pc-hist FRAME]
//               [--dump-ram FILE] [--break PC]  (stop at PC, print the registers)
//               [--watch PC]  (print the registers at each pass, up to 40)
//               PC:rN>HEX     (either: only when register N is at least HEX; :rN=HEX equal; @FRAME from that frame)   (work RAM at the end, big-endian bytes)
//   --data DIR  the set's ROMs (data/dayto2pe)
//   --save DIR  EEPROM and backup RAM read from and written back to DIR
//               (none: a blank cabinet, nothing written)
//   shots: the 2D layers drawn in software (no 3D yet), out/f<frame>.png
#include "../../games/daytona/d2_board.h"
#include "../../games/cab_prepare.h"
#include "../../version.h"
#include "../board/model3.h"
#include "../platform/fs.h"
#include "../platform/env.h"
#include "../recomp/jit.h"
#include "../platform/threads.h"
#include "../video/tilegen.h"
#include "../video/scene.h"
#include "../video/vk_renderer.h"
#include "../ui/logo.h"
#include "../../games/scud/course_pictures.h"
#include "../ui/game_font.h"
#include "../ui/title_picture.h"
#include "../../games/daytona/d2_eeprom.h"
#include "../../net/link.h"
#include <unistd.h>
#include "image.h"
#include "press.h"
#include "../../games/daytona/drive.h"
#include "../../games/daytona/dome.h"
#include "../../games/daytona/race_extras.h"
#include "../../games/daytona/hud_spread.h"
#include "../../games/scud/scud_graft.h"
#include "../board/romset_import.h"
#include <filesystem>
#include <fstream>
#include <iterator>
static std::vector<uint8_t> read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}
#include <chrono>
#include <thread>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <unordered_map>
#include <map>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>
#include <sys/stat.h>
#ifndef _WIN32
#include <dlfcn.h>
#include "../platform/gpu_driver.h"
#endif

namespace {
struct TraceCtx { uint64_t from, count, n = 0; FILE* f; };
void trace_fn(ppc::Cpu& c, uint32_t pc, uint32_t op, void* user) {
    auto* t = static_cast<TraceCtx*>(user);
    uint64_t i = t->n++;
    if (i < t->from) return;
    if (i >= t->from + t->count) { c.trace = nullptr; return; }
    fprintf(t->f, "%08X %08X %08X %08X %08X: %08X\n", c.s.r[3], c.s.r[4], c.s.r[5], c.s.lr, pc, op);
}
m3::Model3* g_board = nullptr;

// M3_NAN_FROM=FRAME (debug, interpreter): from that frame, where NaNs are
// born: a float operation whose inputs are numbers but whose result is NaN,
// or a single-precision load that reads a NaN (with its address); at most 30
struct NanCtx { uint32_t pc = 0, op = 0, ea = 0; bool src_nan = false, pending = false; int said = 0; };
void nan_fn(ppc::Cpu& c, uint32_t pc, uint32_t op, void* user) {
    auto* t = static_cast<NanCtx*>(user);
    auto isnan = [&](int r) { return c.s.f[r] != c.s.f[r]; };
    if (t->pending && t->said < 30) {
        int rd = (t->op >> 21) & 31;
        if (isnan(rd) && !t->src_nan) {
            t->said++;
            fprintf(stderr, "nan: born at %08x (%08x) f%d, ea %08x, lr %08x r3 %08x r15 %08x\n", t->pc, t->op, rd, t->ea, c.s.lr, c.s.r[3], c.s.r[15]);
        }
    }
    uint32_t po = op >> 26, xo = (op >> 1) & 0x3ff;
    int ra = (op >> 16) & 31, rb = (op >> 11) & 31, rc = (op >> 6) & 31;
    t->pending = false;
    if (po == 48 || po == 49) {   // lfs / lfsu
        t->pending = true; t->src_nan = false;
        t->ea = (ra ? c.s.r[ra] : 0) + uint32_t(int32_t(int16_t(op & 0xffff)));
    } else if (po == 59 || (po == 63 && ((xo & 31) >= 18 || xo == 12 || xo == 40 || xo == 72 || xo == 136 || xo == 264))) {
        bool aform = (xo & 31) >= 18;
        t->pending = true; t->ea = 0;
        t->src_nan = aform ? (isnan(ra) || isnan(rb) || isnan(rc)) : isnan(rb);
    }
    t->pc = pc; t->op = op;
}

// M3_CODE_MAP=FILE (debug): which words of work RAM and ROM are run, and
// whether a run word of RAM changes after it was first run
struct CodeMap {
    std::vector<uint32_t> first;       // RAM word when first run (0xffffffff... kept in seen)
    std::vector<uint8_t> seen;         // RAM words run
    std::set<uint32_t> rom;            // ROM words run (by 64-word line)
    uint64_t n = 0;
};
void codemap_fn(ppc::Cpu& c, uint32_t pc, uint32_t op, void* user) {
    auto* m = static_cast<CodeMap*>(user);
    if (pc < 0x800000) {
        uint32_t w = pc >> 2;
        if (!m->seen[w]) { m->seen[w] = 1; m->first[w] = op; }
        else if (m->first[w] != op) { if (m->n++ < 20) fprintf(stderr, "code word %08x changed %08x -> %08x at %llu\n", pc, m->first[w], op, (unsigned long long)c.cycles); m->first[w] = op; }
    } else m->rom.insert(pc & ~0xffu);
}

// --dump-3d / --from-3d: the memories the picture is made from (Real3D and
// tile generator), so the renderer can be tried again on one frame without
// running the game to it. Files are local test data (made from the ROMs:
// never shared).
template <class T> void put(FILE* f, const std::vector<T>& v) { fwrite(v.data(), sizeof(T), v.size(), f); }
template <class T> bool get(FILE* f, std::vector<T>& v) { return fread(v.data(), sizeof(T), v.size(), f) == v.size(); }
template <class T> void put1(FILE* f, const T& v) { fwrite(&v, sizeof v, 1, f); }
template <class T> bool get1(FILE* f, T& v) { return fread(&v, sizeof v, 1, f) == 1; }
constexpr uint32_t PIC_MAGIC = 0x33503244; // "D2P3"
void dump_picture(const m3::Model3& b, const std::string& path) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    const m3::Real3D& r = b.real3d;
    put1(f, PIC_MAGIC);
    put(f, r.culling_ram); put(f, r.display_list_ram); put(f, r.polygon_ram);
    put(f, r.texture_ram[0]); put(f, r.texture_ram[1]);
    put(f, b.char_ram); put(f, b.tile_ram); put(f, b.palette_ram);
    put1(f, b.vid_reg0); put1(f, b.layer_priority); put1(f, b.layer_mod1); put1(f, b.layer_mod2);
    put1(f, b.layer_scroll);
    fclose(f);
}
bool load_picture(m3::Model3& b, const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    m3::Real3D& r = b.real3d;
    uint32_t magic = 0;
    bool ok = get1(f, magic) && magic == PIC_MAGIC && get(f, r.culling_ram) && get(f, r.display_list_ram) &&
              get(f, r.polygon_ram) && get(f, r.texture_ram[0]) && get(f, r.texture_ram[1]) && get(f, b.char_ram) &&
              get(f, b.tile_ram) && get(f, b.palette_ram) && get1(f, b.vid_reg0) && get1(f, b.layer_priority) &&
              get1(f, b.layer_mod1) && get1(f, b.layer_mod2) && get1(f, b.layer_scroll);
    fclose(f);
    std::fill(r.tex_dirty.begin(), r.tex_dirty.end(), 1);
    return ok;
}
// --break PC: stop at the first time the CPU reaches PC, print its registers
// --watch PC: print the registers each time (up to 40 times), go on
struct BreakCtx { uint32_t pc; bool hit = false; bool watch = false; int hits = 0; int creg = -1; uint32_t cmin = 0; unsigned long long from = 0; bool ceq = false; };
void break_fn(ppc::Cpu& c, uint32_t pc, uint32_t, void* user) {
    auto* b = static_cast<BreakCtx*>(user);
    if (pc != b->pc || b->hit) return;
    if (b->creg >= 0 && (b->ceq ? c.s.r[b->creg] != b->cmin : c.s.r[b->creg] < b->cmin)) return;   // --watch PC:rN>HEX / :rN=HEX
    if (b->from && (!g_board || g_board->frame < b->from)) return;   // --watch PC@FRAME
    if (b->watch) {
        if (b->hits++ < 40)
            printf("watch %08x #%d at %llu f%llu: r15 %08x lr %08x r3 %08x r4 %08x r5 %08x r6 %08x r27 %08x r28 %08x r29 %08x r31 %08x\n",
                   pc, b->hits, (unsigned long long)c.cycles, g_board ? (unsigned long long)g_board->frame : 0ULL, c.s.r[15], c.s.lr, c.s.r[3], c.s.r[4], c.s.r[5], c.s.r[6],
                   c.s.r[27], c.s.r[28], c.s.r[29], c.s.r[31]);
        return;
    }
    b->hit = true;
    printf("break at %08x after %llu instructions: lr %08x ctr %08x cr %08x msr %08x\n", pc,
           (unsigned long long)c.cycles, c.s.lr, c.s.ctr, c.s.cr, c.s.msr);
    for (int i = 0; i < 32; i++) printf("r%-2d %08x%s", i, c.s.r[i], (i % 8 == 7) ? "\n" : "  ");
    c.stop = true;
    c.trace = nullptr;
    if (g_board) g_board->halted = true;
}
void usage() {
    fprintf(stderr, "cab603_headless [--data DIR] [--save DIR] [--frames N] [--shot-every K] [--shot F,..] [--out DIR]\n"
                    "            [--trace FROM:COUNT] [--log-io] [--press F-U:NAME,..] [--rtc EPOCH] [--no-sound]\n"
                    "            [--wav FILE] [--pc-hist FRAME] [--mem-every N]  (memory every N frames: RSS, heap, code)\n"
                    "            [--gpu [WxH]] [--wide]  (shots by the Vulkan renderer, 2D + 3D, no window)\n"
                    "            [--dump-3d]  (with each shot: the picture's memories, fNNNNN.pic)\n"
                    "            [--mame-tint]  (textures tinted by MAME's rule, not Supermodel's)\n"
                    "            [--bloom | --no-bloom]  (the glow round lamps, flames and glints; on by default)\n"
                    "            [--car-shadow]  (the AI cars' shadow under the player's car too; off by default, as in the arcade)\n"
                    "            [--arcade-pieces DIR]  (the menus' font.png, title.scene and title.png at --gpu's size; nothing else run)\n"
                    "            [--from-3d FILE.pic]  (draw that frame again: no game run; --variants works)\n"
                    "            [--variants]  (with each shot: every viewport alone, _vpN; back faces kept, _nocull)\n"
                    "            [--dump-ram FILE] [--break PC[:rN>HEX]] [--watch PC[:rN>HEX|:rN=HEX][@FRAME]]\n"
                    "            [--link host|auto|ADDRESS] [--link-port P] [--link-count N]  (linked play, TECHNICAL 13)\n"
                    "            [--import ROOT [ZIP|DIR...]]  (the zips (default roms/, then EmuDeck's, MAME's... folders by name) into ROOT/<set>/, TECHNICAL 16; the last option)\n"
                    "            [--course-pictures DIR]  (Scud's five course photos and cards, TECHNICAL 15)\n");
}
}

static std::unordered_map<uint64_t, uint32_t> sections;   // M3_SECTIONS

// --link: the cabinets gathered before power on; the host MASTER, the others
// SLAVE with the host's settings record (TECHNICAL 13)
static bool start_link(net::NetLink& link, m3::Model3& b, const std::string& to, int port, int count) {
    std::string err;
    const std::string& set = b.cfg.set;
    if (to == "host") {
        if (!link.host(port, set, err)) { fprintf(stderr, "%s\n", err.c_str()); return false; }
        net::Beacon beacon;
        beacon.open_send(port);
        printf("link: hosting on port %d, waiting for %d cabinets\n", port, count);
        for (int waited = 0; link.joined() < count; waited++) {
            if (waited % 10 == 0) beacon.send(port, link.joined(), set, uint32_t(getpid()));
            if (link.take(100, err)) printf("link: cabinet %d joined\n", link.joined());
            else if (!err.empty()) { fprintf(stderr, "%s\n", err.c_str()); err.clear(); }
            if (waited > 1200) { fprintf(stderr, "link: nobody came\n"); return false; }
        }
        if (!m3::d2ee::valid(b.eeprom)) { fprintf(stderr, "link: the host's EEPROM holds no settings yet\n"); return false; }
        m3::d2ee::set_link_id(b.eeprom, 1);
        m3::d2ee::set_car_number(b.eeprom, 1);
        if (!link.start(m3::d2ee::record(b.eeprom), err)) { fprintf(stderr, "%s\n", err.c_str()); return false; }
    } else {
        std::string address = to;
        if (to == "auto") {
            net::Beacon beacon;
            net::Found f;
            if (!beacon.open_listen(port)) { fprintf(stderr, "link: cannot listen for hosts\n"); return false; }
            for (int i = 0; i < 100 && !beacon.poll(f); i++) usleep(100000);
            if (f.address.empty()) { fprintf(stderr, "link: no host found\n"); return false; }
            address = f.address; port = f.port;
            printf("link: found a host at %s:%d\n", address.c_str(), port);
        }
        if (!link.join(address, port, set, err)) { fprintf(stderr, "%s\n", err.c_str()); return false; }
        printf("link: joined %s:%d, waiting for the start\n", address.c_str(), port);
        while (!link.wait_start(100, err))
            if (!err.empty()) { fprintf(stderr, "%s\n", err.c_str()); return false; }
        m3::d2ee::set_record(b.eeprom, link.settings);
        m3::d2ee::set_link_id(b.eeprom, 2);
        m3::d2ee::set_car_number(b.eeprom, link.own());
    }
    printf("link: cabinet %d of %d\n", link.own(), link.count());
    b.comm.link = true;
    b.comm.port = &link;
    return true;
}

// --import: what the zips hold, then every complete set written (as the window's ROMs screen)
static int import_roms(const std::string& root, const std::vector<std::string>& paths, const std::vector<std::string>& named) {
    auto t0 = std::chrono::steady_clock::now();
    for (auto& n : named) printf("also (by name): %s\n", n.c_str());
    m3::roms::Scan sc = m3::roms::scan(paths, named);
    for (auto& u : sc.unreadable) printf("not a zip: %s\n", u.c_str());
    int written = 0;
    for (auto& st : m3::roms::status(sc)) {
        printf("%-9s %s: %d/%d chips\n", st.set.c_str(), st.description.c_str(), st.have, st.total);
        if (!st.complete()) continue;
        std::string err;
        if (!m3::roms::write_set(sc, st.set, root, nullptr, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
        printf("          -> %s/%s/\n", root.c_str(), st.set.c_str());
        written++;
    }
    printf("%.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return written ? 0 : 1;
}

int main(int argc, char** argv) {
    cab::register_arcade_looks();   // the sets' logo, font and title picture frames (arcade_look.h)
    m3::RaceState race_state;   // Daytona's additions to the scene walk, kept from picture to picture (race_extras.h)
    const long long sections_from = getenv("M3_SECTIONS_FROM") ? atoll(getenv("M3_SECTIONS_FROM")) : 0;
    std::string data = "data/dayto2pe", save, out = "out/headless", press_s;
    uint64_t mem_every = 0;   // --mem-every N: a memory line every N frames (the memory-growth plan)
    uint64_t frames = 600, shot_every = 0, trace_from = 0, trace_count = 0;
    std::set<uint64_t> shots;
    bool log_io = false, sound = true;
    int bloom_opt = -1;   // --bloom / --no-bloom (-1: RenderSettings' default)
    std::string wav_path;            // --wav: the mixed sound (44.1 kHz stereo) to a file
    int music_vol = 100, sfx_vol = 100;   // --music-volume / --sfx-volume N: the window's sliders (0..200)
    int dsb_track = -1;              // --dsb-track N: the music board alone plays music N (DSB2 AE 10 N, DSBZ80 AF 6F N) for --seconds
    double seconds = 60;
    std::vector<int16_t> wav;
    uint64_t pc_hist_from = ~0ull;   // --pc-hist FRAME: where the CPU is at each slice's end, from that frame
    std::vector<uint32_t> pcs;
    uint64_t insn_hist_from = ~0ull;   // --insn-hist FRAME: the PC every 1009 instructions run, from that frame
    std::vector<uint32_t> insns;
    std::string dump_ram;
    BreakCtx brk{0};
    bool gpu_shots = false, wide = false, variants = false, dump_3d = false;
    std::string from_3d, logo_path, arcade_dir;
    bool use_dome = false, make_dome = false, dome_outdoor = false;   // stage 9: BotE's dome in PE's BEGINNER; make its pack
    std::string course_pics;               // --course-pictures DIR: Scud's course pictures (ui::make_course_pictures)
    int make_scenery = -1, scenery = -1;   // stage 11 B: Scud course N's scenery (make the pack; draw it)
    bool scud_rolling = false;             // --scud-rolling: every Scud course starts rolling (the window's Scud start setting)
    long scud_off = -1;                    // --scud-course-off F: our select turned off from frame F (the Courses row off mid-session)
    uint64_t drive_from = 0;               // --drive F: our autopilot steers player 1 from frame F (0: off)
    bool scud_mirror = false;              // --mirror: the --scud-course race mirrored (Scud's "reverse", START held at the pick)
    int scud_course = -1;                  // --scud-course N: Scud's course N grafted in at PE's course select (as the window does), its scenery drawn
    int graft_n = -1;                      // --scud-graft N FILE: PE's program ROM with Scud's course N, written (a check against scud_course.py)
    std::string graft_file;
    int gpu_w = 992, gpu_h = 768;
    long long rtc = 946684800; // fixed clock: 2000-01-01, runs repeat exactly
    std::string link_to;             // --link host|auto|ADDRESS (stage 10)
    int link_port = net::DEFAULT_PORT, link_count = 2;   // --link-port; --link-count: the host waits for that many cabinets
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) { usage(); exit(2); } return argv[++i]; };
        if (a == "--version") { printf("Cab603 %s\n", cab603_version()); return 0; }
        else if (a == "--data") data = next();
        else if (a == "--save") save = next();
        else if (a == "--frames") frames = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--mem-every") mem_every = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--shot-every") shot_every = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--shot") { std::string v = next(); for (char* p = v.data(); *p;) { shots.insert(strtoull(p, &p, 0)); if (*p == ',') p++; } }
        else if (a == "--out") out = next();
        else if (a == "--trace") { std::string v = next(); sscanf(v.c_str(), "%llu:%llu", (unsigned long long*)&trace_from, (unsigned long long*)&trace_count); }
        else if (a == "--log-io") log_io = true;
        else if (a == "--press") press_s = next();
        else if (a == "--drive") drive_from = strtoull(next().c_str(), nullptr, 0);   // steer the player along AI line 0 from that frame (laps in tests)
        else if (a == "--rtc") rtc = atoll(next().c_str());
        else if (a == "--no-sound") sound = false;
        else if (a == "--no-baked-light") race_state.baked_light = false;   // Scud courses' cars without the light along the track (TECHNICAL 5d)
        else if (a == "--no-flame-light") race_state.flame_light = false;   // Scud's torches not lighting what is near (TECHNICAL 5d "Flame light")
        else if (a == "--bloom") bloom_opt = 1;   // the glow round the brightest things (TECHNICAL 5d "Bloom"); default: RenderSettings'
        else if (a == "--no-bloom") bloom_opt = 0;
        else if (a == "--car-shadow") race_state.car_shadow = true;   // the player's car gets the AI cars' shadow (off by default, as the arcade; TECHNICAL 5d)
        else if (a == "--no-car-shadow") race_state.car_shadow = false;   // (the default)
        else if (a == "--mame-tint") m3::scene_tint_all = false;   // textures tinted by MAME's rule (TECHNICAL.md 5 "Decals")
        else if (a == "--wav") wav_path = next();
        else if (a == "--music-volume") music_vol = atoi(next().c_str());
        else if (a == "--sfx-volume") sfx_vol = atoi(next().c_str());
        else if (a == "--dsb-track") dsb_track = int(strtol(next().c_str(), nullptr, 0));
        else if (a == "--seconds") seconds = atof(next().c_str());
        else if (a == "--pc-hist") pc_hist_from = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--insn-hist") insn_hist_from = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--dump-ram") dump_ram = next();
        else if (a == "--gpu") {
            gpu_shots = true;
            if (i + 1 < argc && strchr(argv[i + 1], 'x') && argv[i + 1][0] != '-') sscanf(next().c_str(), "%dx%d", &gpu_w, &gpu_h);
        }
        else if (a == "--wide") wide = true;
        else if (a == "--logo") { logo_path = next(); gpu_shots = true; }
        else if (a == "--arcade-pieces") { arcade_dir = next(); gpu_shots = true; }   // the menus' font and title picture (below)   // runs to the set's title frame (below)
        else if (a == "--variants") variants = gpu_shots = true;
        else if (a == "--dump-3d") dump_3d = true;
        else if (a == "--from-3d") { from_3d = next(); gpu_shots = true; }
        else if (a == "--link") link_to = next();
        else if (a == "--link-port") link_port = atoi(next().c_str());
        else if (a == "--link-count") link_count = atoi(next().c_str());
        else if (a == "--dome") use_dome = true;
        else if (a == "--dome-outdoor") use_dome = dome_outdoor = true;   // pack loaded, BEGINNER outdoor unless VIEW held at the select
        else if (a == "--make-dome") make_dome = true;
        else if (a == "--import") {   // stage 12: the player's zips -> ROOT/<set>/, as the window does (romset_import.h)
            std::string root = next();
            std::vector<std::string> paths(argv + i + 1, argv + argc);
            // none given: roms/, then the other programs' folders (as the window)
            const bool dflt = paths.empty();
            if (dflt && std::filesystem::is_directory("roms")) paths.push_back("roms");   // a missing roms/ is no error
            return import_roms(root, paths, dflt ? m3::roms::common_folders() : std::vector<std::string>{});
        }
        else if (a == "--course-pictures") course_pics = next();   // stage 11 B: Scud's five course pictures into DIR
        else if (a == "--make-scenery") make_scenery = atoi(next().c_str());   // stage 11 B: a Scud course's scenery pack
        else if (a == "--scud-course") { scud_course = scenery = atoi(next().c_str()); use_dome = true; }
        else if (a == "--scud-rolling") scud_rolling = true;
        else if (a == "--scud-course-off") scud_off = atol(next().c_str());
        else if (a == "--mirror") scud_mirror = true;
        else if (a == "--scud-graft") { graft_n = atoi(next().c_str()); graft_file = next(); }
        else if (a == "--scenery") { scenery = atoi(next().c_str()); use_dome = true; }   // that pack drawn in place of PE's BEGINNER (a grafted Scud course)
        else if (a == "--watch" || a == "--break") {
            std::string v = next();
            brk.pc = uint32_t(strtoul(v.c_str(), nullptr, 16));
            brk.watch = a == "--watch";
            unsigned r = 0, m = 0;
            size_t c = v.find(":r");
            if (c != std::string::npos && sscanf(v.c_str() + c, ":r%u>%x", &r, &m) == 2) { brk.creg = int(r); brk.cmin = m; }
            else if (c != std::string::npos && sscanf(v.c_str() + c, ":r%u=%x", &r, &m) == 2) { brk.creg = int(r); brk.cmin = m; brk.ceq = true; }
            size_t at = v.find('@');
            if (at != std::string::npos) brk.from = strtoull(v.c_str() + at + 1, nullptr, 10);
        }
        else { usage(); return 2; }
    }
    if (graft_n >= 0) {   // stage 11 B: the graft as the program makes it, written for comparing
        std::vector<uint8_t> pe = read_file("data/dayto2pe/crom.bin"), sc = read_file("data/scudplus/crom.bin");
        m3::scud_graft::Graft g;
        std::string e;
        if (!m3::scud_graft::make(pe, sc, graft_n, g, e)) { fprintf(stderr, "%s\n", e.c_str()); return 1; }
        m3::scud_graft::write(g, pe);
        FILE* f = fopen(graft_file.c_str(), "wb");
        if (!f || fwrite(pe.data(), 1, pe.size(), f) != pe.size()) { fprintf(stderr, "%s: not written\n", graft_file.c_str()); return 1; }
        fclose(f);
        printf("course %d: %zu ranges written to %s\n", graft_n, g.rom.size(), graft_file.c_str());
        return 0;
    }
    if (!course_pics.empty()) {
        std::string e;
        auto t0 = std::chrono::steady_clock::now();
        const bool ok = ui::write_course_pictures("data/scudplus", course_pics, e);
        printf("%s (%.1f s)\n", ok ? ("written: " + course_pics + "/course0..4[_card].png").c_str() : e.c_str(),
               std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        return ok ? 0 : 1;
    }
    if (make_dome || make_scenery >= 0) {   // stage 9: BotE run to its BEGINNER race; the dome pack written (stage 11 B: Scud's course)
        std::string e;
        auto t0 = std::chrono::steady_clock::now();
        const std::string path = getenv("M3_PACK_OUT") ? getenv("M3_PACK_OUT") : make_dome ? m3::dome_pack_path() : m3::scud_scenery_path(make_scenery);
        if (const char* d = getenv("M3_PACK_DUMP")) {   // debug: the run's 3D memories every N frames (from 2600) into --out
            const uint64_t every = strtoull(d, nullptr, 0);
            std::filesystem::create_directories(out);
            m3::scenery_debug_frame = [every, out](m3::Model3& b, uint64_t f) {
                // or that frame only; F-G: every N frames from F to G; F,G,..: those frames
                static uint64_t at = 0, at_end = 0;
                static std::vector<uint64_t> list;
                static const bool once = [] { if (const char* a = getenv("M3_PACK_DUMP_AT")) { char* e; at = strtoull(a, &e, 0); at_end = *e == '-' ? strtoull(e + 1, nullptr, 0) : at;
                    for (list.push_back(at); *e == ','; ) list.push_back(strtoull(e + 1, &e, 0)); if (list.size() < 2) list.clear(); } return true; }();
                (void)once;
                if (!list.empty() ? std::find(list.begin(), list.end(), f) != list.end()
                    : at ? f >= at && f <= at_end && (f - at) % (every ? every : 1) == 0 : every && f >= 2600 && f % every == 0) { char n[64]; snprintf(n, sizeof n, "/f%05llu.pic", (unsigned long long)f); dump_picture(b, out + n); }
            };
        }
        if (getenv("M3_PRINT_VPL")) {   // debug: the frame number between the viewports' light lines
            auto before = m3::scenery_debug_frame;
            m3::scenery_debug_frame = [before](m3::Model3& b, uint64_t f) {
                if (before) before(b, f);
                fprintf(stderr, "frame %llu\n", (unsigned long long)f);
            };
        }
        if (const char* r = getenv("M3_PACK_RAM_AT")) {   // debug: the run's main RAM at these frames (comma separated) -> --out/ramFFFFF.bin
            std::filesystem::create_directories(out);
            std::vector<uint64_t> at;
            for (const char* q = r; *q;) { char* e2; at.push_back(strtoull(q, &e2, 0)); q = *e2 == ',' ? e2 + 1 : e2; if (e2 == q && *q) break; }
            auto before = m3::scenery_debug_frame;
            m3::scenery_debug_frame = [before, at, out](m3::Model3& b, uint64_t f) {
                if (before) before(b, f);
                if (std::find(at.begin(), at.end(), f) == at.end()) return;
                char n[64]; snprintf(n, sizeof n, "/ram%05llu.bin", (unsigned long long)f);
                if (FILE* fp = fopen((out + n).c_str(), "wb")) { fwrite(b.ram.data(), 1, b.ram.size(), fp); fclose(fp); }
            };
        }
        if (const char* pt = getenv("M3_PRINT_TILE")) {   // debug: "L,C,R,NC,NR": frames where that block of tile map L (column C, row R; NC x NR) changes in the pack run (the words)
            std::vector<uint32_t> pats;
            for (const char* q = pt; *q;) { char* e2; pats.push_back(uint32_t(strtoul(q, &e2, 10))); q = *e2 == ',' ? e2 + 1 : e2; if (e2 == q && *q) break; }
            auto before = m3::scenery_debug_frame;
            m3::scenery_debug_frame = [before, pats](m3::Model3& b, uint64_t f) {
                if (before) before(b, f);
                static std::string last;
                std::string now;
                // pats: LAYER, COL0, ROW0, COLS, ROWS: the words of that block of the tile map
                const int L = int(pats[0]), c0 = int(pats[1]), r0 = int(pats[2]), nc = int(pats[3]), nr = int(pats[4]);
                for (int r = r0; r < r0 + nr; r++) {
                    now += " |";
                    for (int c = c0; c < c0 + nc; c++) {
                        const int i = L * 4096 + r * 64 + c;
                        const uint8_t* p = b.tile_ram.data() + ((i & ~1) * 2);
                        const uint32_t w = uint32_t(p[0]) | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24;
                        const uint16_t t = (i & 1) ? uint16_t(w) : uint16_t(w >> 16);
                        char n[16]; snprintf(n, sizeof n, " %04x", t); now += n;
                    }
                }
                if (now != last) { fprintf(stderr, "tiles frame %llu:%s\n", (unsigned long long)f, now.empty() ? " none" : now.c_str()); last = now; }
            };
        }
        if (const char* pk = getenv("M3_PACK_POKE")) {   // debug: "F,ADDR,VALUE[,ADDR,VALUE..]" (hex address and 32-bit value) written into RAM at frame F of the pack run
            std::vector<uint32_t> v;
            for (const char* q = pk; *q;) { char* e2; v.push_back(uint32_t(strtoul(q, &e2, v.empty() ? 10 : 16))); q = *e2 == ',' ? e2 + 1 : e2; if (e2 == q && *q) break; }
            auto before = m3::scenery_debug_frame;
            m3::scenery_debug_frame = [before, v](m3::Model3& b, uint64_t f) {
                if (before) before(b, f);
                if (v.empty() || f != v[0]) return;
                for (size_t i = 1; i + 1 < v.size(); i += 2)
                    for (int k = 0; k < 4; k++) if (v[i] + k < b.ram.size()) b.ram[v[i] + k] = uint8_t(v[i + 1] >> (24 - 8 * k));
            };
        }
        bool ok = make_dome ? m3::make_dome_pack("data/daytona2", path, e, [](float p) { printf("\rdome: %3.0f%%", p * 100); fflush(stdout); })
                            : m3::make_scenery_pack("data/scudplus", m3::scud_course_source(make_scenery), path, e,
                                                    [](float p) { printf("\rscenery: %3.0f%%", p * 100); fflush(stdout); });
        printf("\n%s (%.1f s)\n", ok ? ("written: " + path).c_str() : e.c_str(),
               std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        return ok ? 0 : 1;
    }
    auto board = std::make_unique<m3::Model3>();
    m3::d2_attach(*board);   // Cab603's hooks (d2_board.h; the game's until the shell is split, phase 1 step 6)
    g_board = board.get();
    std::string err;
    if (!board->load(data, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (!save.empty()) board->load_nvram(save);
    // a new EEPROM made LINK ID SINGLE first (as the window; M3_NEW_EEPROM=1: left as the game makes it, MASTER)
    if (!getenv("M3_NEW_EEPROM") && !m3::d2ee::valid(board->eeprom)) {
        if (!getenv("M3_NO_JIT")) board->enable_recompiler();
        board->rtc.fixed = rtc;
        if (!board->single_if_new(err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
        printf("a new EEPROM: LINK ID SINGLE\n");
    }
    if (!logo_path.empty()) frames = std::max<uint64_t>(frames, ui::logo_frame(board->cfg.set));
    board->rtc.fixed = rtc;
    if (const char* l = getenv("M3_IO_LOG")) {   // debug: the 315-5649's reads and writes over frames FROM-UNTIL
        unsigned long long f0 = 0, f1 = 0;
        if (sscanf(l, "%llu-%llu", &f0, &f1) == 2) { board->io.log_from = f0; board->io.log_until = f1; board->io.log_frame = &board->frame; }
    }
    board->log_io = log_io;
    board->sound_enabled = sound;
    board->dsb.volume = board->dsbz.volume = float(music_vol) / 100.0f;
    board->sfx_volume = float(sfx_vol) / 100.0f;
    if (const char* g = getenv("M3_GAME_SETTINGS")) {   // debug: "difficulty,game_mode,coin" into the EEPROM before power on
        m3::D2Settings ds;
        if (m3::d2_get_settings(board->eeprom, ds)) {
            sscanf(g, "%d,%d,%d", &ds.difficulty, &ds.game_mode, &ds.coin_setting);
            printf("game settings: %s\n", m3::d2_set_settings(board->eeprom, ds) ? "written" : "not written");
        } else printf("game settings: the EEPROM holds none yet\n");
    }
    if (const char* g = getenv("M3_EEPROM_POKE")) {   // debug: "OFF=VAL,..." record bytes (both copies), the CRC made again
        using namespace m3::d2ee;
        for (const char* q = g; *q;) {
            int off = 0, val = 0, n = 0;
            if (sscanf(q, "%i=%i%n", &off, &val, &n) != 2) break;
            set(board->eeprom, off, uint8_t(val));
            q += n;
            if (*q == ',') q++;
        }
    }
    net::NetLink link;
    if (!link_to.empty() && !start_link(link, *board, link_to, link_port, link_count)) return 1;
    board->power_on();
    if (!getenv("M3_NO_JIT")) {
        board->enable_recompiler();
        if (getenv("M3_JIT_WAIT")) {   // timing: the cached blocks compiled before the game starts
            auto w0 = std::chrono::steady_clock::now();
            board->jit->wait_idle();
            printf("recompiler: cached blocks compiled in %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count());
        }
    }
    if (dsb_track >= 0) {   // the music board alone: its program boots, then hears AE 10 N (DSB2) / AF 6F N (DSBZ80)
        const bool z = board->dsbz.present();
        if (!z && !board->dsb.present()) { fprintf(stderr, "no music board in this set\n"); return 1; }
        std::vector<int16_t> pcm;
        if (z) board->dsbz.play_track(dsb_track); else board->dsb.play_track(dsb_track);
        const int chunk = 441;
        double over_at = -1;
        for (double t = 0; t < seconds; t += double(chunk) / 44100) {
            size_t first = pcm.size() / 2;
            pcm.resize(pcm.size() + chunk * 2, 0);
            if (z) board->dsbz.run(chunk, pcm, first); else board->dsb.run(chunk, pcm, first);
            if (over_at < 0 && (z ? board->dsbz.track_over() : board->dsb.track_over())) over_at = t;
        }
        double sum = 0; int peak = 0;
        for (int16_t v : pcm) { sum += double(v) * v; peak = std::max(peak, std::abs(int(v))); }
        const uint64_t plays = z ? board->dsbz.plays : board->dsb.plays, loops = z ? board->dsbz.loops : board->dsb.loops;
        const uint64_t mf = z ? board->dsbz.frames_decoded : board->dsb.frames_decoded;
        const uint32_t ls = z ? board->dsbz.last_start : board->dsb.last_start, le = z ? board->dsbz.last_end : board->dsb.last_end;
        printf("%s music %02x: plays %llu, loops %llu, MPEG frames %llu, last %06x-%06x, RMS %.0f, peak %d, over at %.1f s\n",
               z ? "DSBZ80" : "DSB2", dsb_track, (unsigned long long)plays, (unsigned long long)loops, (unsigned long long)mf,
               ls, le, std::sqrt(sum / std::max<size_t>(pcm.size(), 1)), peak, over_at);
        wav = std::move(pcm);
        frames = 0;
    }
    // debug: the sound board alone (TECHNICAL 15 "Scud's sound board alone"):
    // M3_SOUND_ALONE="SETUP|CMDS" in hex bytes; the set-up after the reset, the
    // commands at 1.75 s; --seconds of it to --wav, its level printed
    if (const char* sa = getenv("M3_SOUND_ALONE")) {
        auto hex = [](const std::string& t) { std::vector<uint8_t> v; for (size_t i = 0; i < t.size();) { char* e; long x = strtol(t.c_str() + i, &e, 16); if (e == t.c_str() + i) { i++; continue; } v.push_back(uint8_t(x)); i = size_t(e - t.c_str()); } return v; };
        const std::string s = sa; const size_t bar = s.find('|');
        board->sound.start_alone(hex(s.substr(0, bar)));
        std::vector<uint8_t> cmds = bar == std::string::npos ? std::vector<uint8_t>{} : hex(s.substr(bar + 1));
        std::vector<int16_t> pcm; const int chunk = 441; bool sent = false;
        for (double t = 0; t < seconds; t += double(chunk) / 44100) {
            if (!sent && t >= 1.75) { for (uint8_t c : cmds) board->sound.from_main(c); sent = true; }
            board->sound.run(chunk, pcm);
        }
        double sum = 0, sum_after = 0; int peak = 0; size_t n_after = 0;
        for (size_t i = 0; i < pcm.size(); i++) { const double v = pcm[i]; sum += v * v; peak = std::max(peak, std::abs(int(pcm[i]))); if (i >= size_t(1.75 * 44100 * 2)) { sum_after += v * v; n_after++; } }
        printf("sound alone: RMS %.0f, after the commands %.0f, peak %d\n", std::sqrt(sum / std::max<size_t>(pcm.size(), 1)), std::sqrt(sum_after / std::max<size_t>(n_after, 1)), peak);
        wav = std::move(pcm);
        frames = 0;
    }
    plat::make_dir("out");
    plat::make_dir(out);
    auto presses = m3::parse_presses(press_s);
    TraceCtx tc{trace_from, trace_count, 0, nullptr};
    if (trace_count) {
        tc.f = fopen((out + "/trace.tr").c_str(), "w");
        board->cpu.trace = trace_fn;
        board->cpu.trace_user = &tc;
    }
    CodeMap cmap;
    if (getenv("M3_CODE_MAP")) {
        cmap.first.assign(0x200000, 0); cmap.seen.assign(0x200000, 0);
        board->cpu.trace = codemap_fn; board->cpu.trace_user = &cmap;
    }
    if (brk.pc) { board->cpu.trace = break_fn; board->cpu.trace_user = &brk; }
    printf("%s: step %x, CPU %u MHz, %u instructions per line, 315-5881 key %08x\n", board->cfg.set.c_str(),
           board->cfg.step, board->cpu_hz / 1000000, board->cycles_per_line, board->cfg.key_5881);
    std::map<uint32_t, uint64_t> io_hist;
    if (getenv("M3_IO_HIST")) board->io_hist = &io_hist;   // debug: device accesses by page
    auto t0 = std::chrono::steady_clock::now();
    std::vector<uint32_t> rgba;
    // --gpu: the renderer with no window (it draws into its own image)
    m3::VkRenderer gpu;
    m3::Scene scene, prev_scene, between;   // (prev, between: M3_SMOOTH_T, motion smoothing)
    static m3::DomePack dome;
    m3::DomeChoice dome_choice;   // VIEW held on the course select: the other scenery for that game
    m3::scud_graft::Hook scud_hook;   // --scud-course
    scud_hook.rolling = scud_rolling;
    m3::bowling::Game bowling;        // SUPER BEGINNER's pins (with --scud-course 4)
    std::shared_ptr<const std::vector<uint32_t>> hit_art;   // the tank's hit counters' row (SB's pack)
    bool bowling_on = false;
    scud_hook.ask = scud_course >= 0;   // as the window: Daytona's select passed on its own once chosen
    if (use_dome) {
        std::string e;
        const bool scud = scenery >= 0;
        dome.fill_flipbook_holes = !scud;   // (as the window: the dome's pack only)
        const std::string pack = getenv("M3_PACK_IN") ? getenv("M3_PACK_IN") : scud ? m3::scud_scenery_path(scenery) : m3::dome_pack_path();   // debug: another pack
        if (!dome.load(pack, scud ? "data/scudplus/vrom.bin" : "data/daytona2/vrom.bin", e)) {
            fprintf(stderr, "--dome / --scenery: %s (make it with --make-dome / --make-scenery N)\n", e.c_str());
            return 1;
        }
        if (scud) { dome.map_node = m3::scud_map_node(scenery); dome.own_light = !getenv("M3_PE_LIGHT"); }   // Scud's HUD map and lighting in place of PE's (M3_PE_LIGHT debug: PE's)
        printf("dome: %zu sections, %zu camera positions\n", dome.sections.size(), dome.samples());
        m3::race_extras(scene).pack = m3::race_extras(prev_scene).pack = dome_outdoor ? nullptr : &dome;
        gpu.graft_sheet[0] = dome.mem.texture_ram[0].data();
        gpu.graft_sheet[1] = dome.mem.texture_ram[1].data();
        gpu.graft_dirty = true;
    }
    std::vector<uint32_t> below, above;
    if (gpu_shots) {
#ifndef _WIN32
        // M3_VK_DRIVER=lib.so: that Vulkan driver opened directly, no loader (a test of a custom
        // driver such as Turnip from adb's shell; plat::gpu_driver::open_library, the app's way on Mali; TECHNICAL 17 "Custom GPU drivers")
        if (const char* drv = getenv("M3_VK_DRIVER"); drv && *drv) {
            std::string e;
            void* g = plat::gpu_driver::open_library(drv, e);
            if (!g) { fprintf(stderr, "M3_VK_DRIVER: %s: %s\n", drv, e.c_str()); return 1; }
            gpu.use_loader(reinterpret_cast<PFN_vkGetInstanceProcAddr>(g));
            printf("Vulkan driver: %s\n", drv);
        }
#endif
        if (!gpu.init({}, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
        m3::RenderSettings rs;
        rs.width = gpu_w; rs.height = gpu_h; rs.widescreen = wide;
        if (getenv("M3_MAX_ASPECT")) rs.max_aspect = float(atof(getenv("M3_MAX_ASPECT")));
        gpu.set_layout(std::make_unique<m3::HudSpread>());   // Cab603's widescreen layout (hud_spread.h)
        if (getenv("M3_NO_SPREAD")) rs.game_layout = false;   // debug: the HUD left where the arcade draws it
        if (getenv("M3_ZOOM")) rs.zoom = float(atof(getenv("M3_ZOOM")));   // debug: RenderSettings::zoom
        if (bloom_opt >= 0) rs.bloom = bloom_opt != 0;
        gpu.set_output(rs);
        printf("GPU: %s (%s)%s, shots %dx%d%s\n", gpu.device_name.c_str(), gpu.driver_info.c_str(), gpu.vulkan11() ? " (Vulkan 1.1: render passes)" : "", gpu_w, gpu_h, wide ? " widescreen" : "");
    }
    if (!arcade_dir.empty()) {
        // --arcade-pieces DIR: what the window's PREPARE makes for the menus'
        // arcade look (the logo's run on a board of its own: font.png,
        // title.scene), then title.png drawn from the file at --gpu's size
        auto t = std::chrono::steady_clock::now();
        ui::LogoSource src;
        if (!ui::run_to_logo(cab::logo_board(), data, src, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
        const double run_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
        plat::make_dir(arcade_dir);
        if (!src.font.empty() && write_png((arcade_dir + "/font.png").c_str(), src.font.data(), ui::GAME_FONT_W, ui::GAME_FONT_H, true))
            printf("font: %s/font.png\n", arcade_dir.c_str());
        else fprintf(stderr, "font: not made\n");
        const std::string ts = ui::title_scene_path(arcade_dir);
        if (!src.title || !ui::save_title_scene(ts, *src.title, src.title_sheet0, src.title_sheet1, err)) { fprintf(stderr, "title: %s\n", src.title ? err.c_str() : "not drawn"); return 1; }
        m3::Scene ttl;
        std::vector<uint16_t> s0, s1, px16;
        if (!ui::load_title_scene(ts, ttl, s0, s1)) { fprintf(stderr, "title: %s not read back\n", ts.c_str()); return 1; }
        std::vector<uint32_t> px;
        t = std::chrono::steady_clock::now();
        if (!ui::draw_title_picture(gpu, ttl, s0, s1, gpu_w, gpu_h, board->cfg.set, px)) { fprintf(stderr, "title: not drawn\n"); return 1; }
        const double draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        write_png((arcade_dir + "/title.png").c_str(), px.data(), gpu_w, gpu_h);
        printf("title: %s (%zu+%zu vertices), %s/title.png %dx%d; run %.1f s, drawn in %.0f ms\n", ts.c_str(), ttl.opaque.size(), ttl.alpha.size(),
               arcade_dir.c_str(), gpu_w, gpu_h, run_s, draw_ms);
        return 0;
    }
    uint64_t last_3d = 0, frames_3d = 0;
    board->on_3d_frame = [&]() { frames_3d++; last_3d = board->frame; };
    auto take_shot = [&](uint64_t fr) {
        char name[512];
        snprintf(name, sizeof name, "%s/f%05llu.png", out.c_str(), (unsigned long long)fr);
        if (gpu_shots) {
            int lw = gpu.layer_width();   // (M3_MAX_ASPECT: RenderSettings::max_aspect, debug)
            below.assign(size_t(lw) * 384, 0);
            above.assign(size_t(lw) * 384, 0);
            uint8_t moving[384] = {};
            std::vector<uint32_t> overlay;
            if (!getenv("M3_NO_LAYERS")) {  // debug: the 3D alone
                m3::TileGen::draw(*board, false, below.data(), lw);
                if (const m3::RaceExtras* rs = m3::race_extras(std::as_const(scene)); rs && rs->pack) m3::draw_sky(*rs->pack, rs->sky_x, below.data(), lw);   // SB's sky (the pack's)
                m3::TileGen::draw(*board, true, above.data(), lw, moving);
                m3::bowling::Hud hud = bowling.hud();
                hud.hits_on = bowling_on && scud_hook.special_now(*board) == 2 && scud_hook.race_shown(*board);   // the tank's hit counters
                if (hud.hits_on) { std::copy(scud_hook.sp.hits, scud_hook.sp.hits + 3, hud.hits); hud.hit_art = hit_art; }
                if (bowling_on && hud.shown()) {   // SB's bowling (ours, over the game's layers, spread on its own)
                    overlay.assign(size_t(lw) * 384, 0);
                    hud.mirror = scud_hook.mirrored(*board);
                    m3::bowling::draw_hud(hud, overlay.data(), lw);
                }
            } else if (getenv("M3_BG")) {   // debug: the 3D alone over one colour (0xAABBGGRR)
                uint32_t c = uint32_t(strtoul(getenv("M3_BG"), nullptr, 16));
                std::fill(below.begin(), below.end(), c);
            }
            if (getenv("M3_LAYERS_WIDE")) {   // debug: the layers as drawn at the window's width (_below, _above)
                std::string base = name;
                base.resize(base.size() - 4);
                write_png((base + "_below.png").c_str(), below.data(), lw, 384);
                write_png((base + "_above.png").c_str(), above.data(), lw, 384);
                for (int y = 0; y < 384; y++) if (moving[y]) fprintf(stderr, "moving %d\n", y);
            }
            gpu.set_layers(below.data(), above.data(), lw, moving, overlay.empty() ? nullptr : overlay.data());
            if (getenv("M3_PRINT_REACH")) {   // debug: how far out of the 4:3 picture models are still drawn (x/w of their origins)
                int n12 = 0, n16 = 0, n22 = 0, all = 0;
                float mx = 0;
                for (const auto& in : scene.instances) {
                    if (in.viewport >= scene.viewports.size()) continue;
                    const auto& v = scene.viewports[in.viewport];
                    if (v.w < 400 || v.priority == 3) continue;   // the main view
                    float w = -in.m[3][2];
                    if (w < 1.0f) continue;
                    float x = std::fabs(in.m[3][0] * v.sx * 0.5f / w);
                    all++; mx = std::max(mx, x);
                    n12 += x > 1.2f; n16 += x > 1.6f; n22 += x > 2.2f;
                }
                fprintf(stderr, "reach frame %llu: %d models, beyond 1.2: %d, 1.6: %d, 2.2: %d, max %.2f\n", (unsigned long long)fr, all, n12, n16, n22, double(mx));
            }
            const m3::Scene* shown = &scene;
            if (const char* st = getenv("M3_SMOOTH_T"))   // debug: the picture that fraction of the way from the last scene
                if (m3::scene_between(prev_scene, scene, float(atof(st)), between)) shown = &between;
            gpu.draw(shown, &board->real3d, nullptr);
            gpu.read_back(rgba);
            if (const char* rep = getenv("M3_DRAW_REPEAT")) {   // debug: the time a picture takes to draw (GPU included)
                int n = atoi(rep);
                auto t0 = std::chrono::steady_clock::now();
                // M3_DRAW_NO_READ: only the last read back (the window's case: each draw waits for the one before)
                static const bool no_read = getenv("M3_DRAW_NO_READ") != nullptr;
                double cpu = 0;
                // M3_DRAW_GAP_MS: the CPU idle that long after each picture is done (the GPU's clock under a window's load)
                static const int gap_ms = getenv("M3_DRAW_GAP_MS") ? atoi(getenv("M3_DRAW_GAP_MS")) : 0;
                double gpu_ms = 0;
                for (int i = 0; i < n; i++) {
                    const auto d0 = std::chrono::steady_clock::now();
                    gpu.draw(shown, &board->real3d, nullptr); cpu += gpu.cpu_ms;
                    if (i == 0) gpu.gpu_draw_mean();
                    if (!no_read || i == n - 1) gpu.read_back(rgba);
                    gpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - d0).count();
                    if (gap_ms) std::this_thread::sleep_for(std::chrono::milliseconds(gap_ms));
                }
                (void)gpu_ms;
                if (const double g = gpu.gpu_draw_mean()) fprintf(stderr, "draw: the GPU's own time %.2f ms a picture (%d ms gaps; M3_LOG_GPU_TIME)\n", g, gap_ms);
                double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / std::max(n, 1);
                fprintf(stderr, "draw: %.2f ms a picture (%dx%d, %s); the CPU's part %.2f ms\n", ms, gpu_w, gpu_h,
                        no_read ? "read back once" : "read back included", cpu / std::max(n, 1));
            }
            write_png(name, rgba.data(), gpu_w, gpu_h);
            if (variants) {
                // the scene again from the same memories, with the walker's debug switches
                std::string base(name, strlen(name) - 4);
                auto shoot = [&](const std::string& suffix) {
                    m3::Scene v;
                    v.build(board->real3d);
                    gpu.draw(&v, &board->real3d, nullptr);
                    gpu.read_back(rgba);
                    write_png((base + suffix + ".png").c_str(), rgba.data(), gpu_w, gpu_h);
                    return v;
                };
                printf("frame %llu: %zu viewports, %u nodes, %u models, %u polygons\n", (unsigned long long)fr,
                       scene.viewports.size(), scene.nodes, scene.models, scene.polygons);
                for (size_t k = 0; k < scene.viewports.size(); k++) {
                    const auto& vp = scene.viewports[k];
                    float zmin = 1e30f, zmax = -1e30f;
                    for (uint32_t t = 0; t < vp.opaque_count; t++) {
                        float z = scene.opaque[vp.first_opaque + t].pos[2];
                        zmin = std::min(zmin, z); zmax = std::max(zmax, z);
                    }
                    printf("  vp %zu: view z %.3f .. %.3f, frustum scale %.3f x %.3f\n", k, zmin, zmax, vp.sx, vp.sy);
                    printf("  vp %zu: priority %d, %.0f,%.0f %.0fx%.0f, %u opaque + %u translucent triangles, fog %.3f/%.3f\n", k,
                           vp.priority, vp.x, vp.y, vp.w, vp.h, vp.opaque_count, vp.alpha_count, vp.fog_density, vp.fog_start);
                    plat::set_env("M3_ONLY_VP", std::to_string(k));
                    shoot("_vp" + std::to_string(k));
                }
                plat::unset_env("M3_ONLY_VP");
                plat::set_env("M3_NO_CULL", "1");
                shoot("_nocull");
                plat::unset_env("M3_NO_CULL");
            }
        } else {
            m3::TileGen::draw_all(*board, rgba);
            write_png(name, rgba.data(), m3::TileGen::W, m3::TileGen::H);
        }
            if (dump_3d) dump_picture(*board, std::string(name, strlen(name) - 4) + ".pic");
};
    if (!from_3d.empty()) {
        // one frame's picture again, from its memories (no game run)
        if (!load_picture(*board, from_3d)) { fprintf(stderr, "%s: not a picture dump\n", from_3d.c_str()); return 1; }
        if (getenv("M3_RECORD_TEST")) {   // debug: the dome recorder on this frame
            m3::SectionRecord rec;
            const std::string which = getenv("M3_RECORD_TEST");   // bote (1), pe, scud
            rec.ranges = which == "pe" ? std::vector<std::pair<uint32_t, uint32_t>>{{m3::PE_COURSE_LO, m3::PE_COURSE_HI}}
                       : which == "scud" ? m3::scud_course_source(0).ranges : m3::bote_dome_source().ranges;
            m3::Scene::record(board->real3d, rec);
            printf("record: %zu sections, camera %.1f %.1f %.1f\n", rec.nodes.size(), rec.cam[0], rec.cam[1], rec.cam[2]);
            if (rec.have_light)
                printf("  light: sun (world) %.3f %.3f %.3f x%.3f ambient %.3f; fog %.3f %.3f %.3f density %g start %.3f ambient %.3f\n",
                       rec.light[0], rec.light[1], rec.light[2], rec.light[3], rec.light[4], rec.light[5], rec.light[6], rec.light[7],
                       rec.light[8], rec.light[9], rec.light[10]);
        }
        if (getenv("M3_SECTIONS")) m3::scene_sections(&sections);   // the static nodes of this frame too
        if (const char* pc = getenv("M3_PLAYER_CAR")) {   // debug: the player's car place (a .pic lacks it; M3_PRINT_SHADOW lists the bodies met)
            float x, y, z;
            if (sscanf(pc, "%f,%f,%f", &x, &y, &z) == 3) m3::race_extras(scene).player_car = {x, y, z, x, y, z};
        }
        m3::RaceExtras& rx = m3::race_extras(scene);   // Daytona's additions to the walk (race_extras.h)
        rx.st = &race_state;
        scene.build(board->real3d);
        if (const char* sf = getenv("M3_SECTIONS"))
            if (FILE* f = fopen(sf, "w")) {
                for (auto& [k, n] : sections) fprintf(f, "%06x %06x %u\n", unsigned(k >> 32), unsigned(k & 0xffffff), n);
                fclose(f);
            }
        if (getenv("M3_PRINT_VP"))   // debug: the viewports
            for (size_t i = 0; i < scene.viewports.size(); i++) {
                auto& v = scene.viewports[i];
                printf("vp %zu: pri %d at %.0f,%.0f %.0fx%.0f scale %.3f,%.3f, %u opaque %u alpha triangles\n", i, v.priority, v.x, v.y, v.w, v.h,
                       v.sx, v.sy, v.opaque_count / 3, v.alpha_count / 3);
                printf("    sun %.3f %.3f %.3f x%.3f ambient %.3f; fog %.3f %.3f %.3f density %g start %.3f ambient %.3f\n", v.sun[0], v.sun[1],
                       v.sun[2], v.sun_intensity, v.ambient, v.fog[0], v.fog[1], v.fog[2], v.fog_density, v.fog_start, v.fog_ambient);
            }
        if (const char* pb = getenv("M3_PRINT_BIG"))   // debug: instances of at least N vertices (cars: ~1700)
            for (const auto& in : scene.instances)
                if (in.opaque_count + in.alpha_count >= uint32_t(atoi(pb)))
                    printf("big vp %u key %016llx T %.1f %.1f %.1f, %u+%u vertices\n", in.viewport, (unsigned long long)in.key, in.m[3][0],
                           in.m[3][1], in.m[3][2], in.opaque_count, in.alpha_count);
        if (const char* pk = getenv("M3_PICK")) {   // debug: triangles over a point of the 496x384 screen (x,y; y down), nearest first
            float px = 0, py = 0;
            sscanf(pk, "%f,%f", &px, &py);
            struct Hit { float w; size_t vp; const m3::SceneVertex* t; bool alpha; };
            std::vector<Hit> hits;
            for (size_t vi = 0; vi < scene.viewports.size(); vi++) {
                const auto& v = scene.viewports[vi];
                auto scan = [&](const std::vector<m3::SceneVertex>& list, uint32_t first, uint32_t count, bool alpha) {
                    // homogeneous 2D test (works for triangles crossing the eye plane)
                    const float qx = (px - v.x) / (v.w * 0.5f) - 1.0f, qy = (py - v.y) / (v.h * 0.5f) - 1.0f;
                    for (uint32_t i = first; i + 3 <= first + count; i += 3) {
                        float c[3][3];
                        for (int k = 0; k < 3; k++) {
                            const auto& p = list[i + k].pos;
                            c[k][0] = p[0] * v.sx * 0.5f; c[k][1] = p[1] * v.sy * 0.5f; c[k][2] = -p[2];
                        }
                        auto det = [](const float* a, const float* b, const float* d) {
                            return a[0] * (b[1] * d[2] - b[2] * d[1]) - a[1] * (b[0] * d[2] - b[2] * d[0]) + a[2] * (b[0] * d[1] - b[1] * d[0]);
                        };
                        const float q[3] = {qx, qy, 1.0f};
                        float e0 = det(q, c[1], c[2]), e1 = det(c[0], q, c[2]), e2 = det(c[0], c[1], q);
                        float a = e0 + e1 + e2;   // = det(c0, c1, c2) scaled; barycentric weights e/a over w
                        if (a == 0) continue;
                        float b0 = e0 / a, b1 = e1 / a, b2 = e2 / a;
                        if (b0 < 0 || b1 < 0 || b2 < 0) continue;
                        // the point of the triangle's plane seen there: sum b_k * vertex_k
                        float w = b0 * c[0][2] + b1 * c[1][2] + b2 * c[2][2];
                        if (!(w > 0)) continue;
                        hits.push_back({w, vi, &list[i], alpha});
                    }
                };
                scan(scene.opaque, v.first_opaque, v.opaque_count, false);
                scan(scene.alpha, v.first_alpha, v.alpha_count, true);
            }
            std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.w < b.w; });
            for (const auto& h : hits) {
                const auto& list = h.alpha ? scene.alpha : scene.opaque;
                const uint32_t idx = uint32_t(h.t - list.data());
                unsigned long long key = 0;
                const m3::SceneInstance* hit_in = nullptr;
                for (const auto& in : scene.instances) {
                    const uint32_t f = h.alpha ? in.first_alpha : in.first_opaque, n = h.alpha ? in.alpha_count : in.opaque_count;
                    if (idx >= f && idx < f + n) { key = (unsigned long long)in.key; hit_in = &in; break; }
                }
                if (hit_in) {   // the instance: its place (view space) and its vertices' depth range
                    float zmin = 1e30f, zmax = -1e30f;
                    for (uint32_t k = hit_in->first_opaque; k < hit_in->first_opaque + hit_in->opaque_count; k++) { zmin = std::min(zmin, -scene.opaque[k].pos[2]); zmax = std::max(zmax, -scene.opaque[k].pos[2]); }
                    printf("  instance T %.2f %.2f %.2f, %u+%u vertices, w %.2f..%.2f\n", hit_in->m[3][0], hit_in->m[3][1], hit_in->m[3][2], hit_in->opaque_count, hit_in->alpha_count, zmin, zmax);
                    printf("  rows %.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f\n", hit_in->m[0][0], hit_in->m[0][1], hit_in->m[0][2],
                           hit_in->m[1][0], hit_in->m[1][1], hit_in->m[1][2], hit_in->m[2][0], hit_in->m[2][1], hit_in->m[2][2]);
                }
                printf("pick vp %zu pri %d w %.1f %s tex0 %08x flags %08x color %08x uv %.0f,%.0f key %016llx shade %.3f %.3f %.3f n %.2f %.2f %.2f\n", h.vp, scene.viewports[h.vp].priority, double(h.w),
                       h.alpha ? "alpha" : "opaque", h.t->tex0, h.t->flags, h.t->color, double(h.t->uv[0]), double(h.t->uv[1]), key,
                       double(h.t[0].shade), double(h.t[1].shade), double(h.t[2].shade), double(h.t->normal[0]), double(h.t->normal[1]), double(h.t->normal[2]));
            }
        }
        take_shot(0);
        if (getenv("M3_LAYERS")) {   // debug: each tile layer alone (_layerN), on black
            const int dbg = atoi(getenv("M3_LAYERS")) - 1, lw = dbg & 8 ? 512 : m3::TileGen::W;   // 8: the whole tile map
            if (getenv("M3_PAL_INDEX"))   // debug: each palette entry its own colour (index n = B:G:R 5 bits each), transparency kept
                for (uint32_t n = 0; n < 0x8000; n++) {
                    uint8_t* e = board->palette_ram.data() + n * 4;
                    const uint32_t c = (uint32_t(e[0]) | uint32_t(e[1]) << 8) & 0x8000u;
                    e[0] = uint8_t(n); e[1] = uint8_t((n >> 8) & 0x7f) | uint8_t(c >> 8);
                }
            for (int l = 0; l < 4; l++) {
                std::vector<uint32_t> px(size_t(lw) * m3::TileGen::H, 0xff000000u);
                m3::TileGen::draw_one(*board, l, px.data(), lw, dbg);
                write_png((out + "/f00000_layer" + std::to_string(l) + ".png").c_str(), px.data(), lw, m3::TileGen::H);
            }
            printf("layer priority %04x, vid_reg0 %016llx\n", board->layer_priority, (unsigned long long)board->vid_reg0);
        }
        gpu.shutdown();
        return 0;
    }
    static const uint64_t reboot_at = getenv("M3_REBOOT_AT") ? strtoull(getenv("M3_REBOOT_AT"), nullptr, 0) : 0;   // debug: power on again then
    for (uint64_t f = 0; f < frames; f++) {
        if (reboot_at && f == reboot_at) {
            if (!save.empty()) board->save_nvram(save);
            if (!save.empty()) board->load_nvram(save);
            board->power_on();
            if (board->jit) printf("reboot at %llu: %llu compiled blocks kept\n", (unsigned long long)f, (unsigned long long)board->jit->kept_blocks);
        }
        static NanCtx nan_ctx;
        if (const char* nf = getenv("M3_NAN_FROM"); nf && f == strtoull(nf, nullptr, 10) && !board->cpu.trace) {
            board->cpu.trace = nan_fn;
            board->cpu.trace_user = &nan_ctx;
        }
        m3::apply_presses(*board, presses);
        scud_hook.inputs(*board);
        if (drive_from && board->frame >= drive_from && !scud_hook.asking && !scud_hook.passing) m3::drive(*board, board->frame % (getenv("M3_DRIVE_EVERY") ? atoi(getenv("M3_DRIVE_EVERY")) : 300) == 0);
        if (const char* dp = getenv("M3_PRINT_DL_POINT")) {   // debug: display-list words pointing into culling words LO-HI (hex), printed when they change (bug 24: the LED board's message)
            static uint32_t lo = 0, hi = 0; static std::vector<uint32_t> seen;
            if (!hi) { sscanf(dp, "%x-%x", &lo, &hi); seen.assign(board->real3d.display_list_ram.size(), 0); }
            const auto& dl = board->real3d.display_list_ram;
            for (size_t i = 0; i < dl.size(); i++) {
                const uint32_t w = dl[i] & 0xffffff;
                if (w >= lo && w < hi && dl[i] != seen[i]) { printf("dl %llu: word %06zx -> %08x\n", (unsigned long long)board->frame, 0x800000 + i, dl[i]); seen[i] = dl[i]; }
            }
        }
        if (const char* bl = getenv("M3_PRINT_BLINK")) {   // debug, PE: cars within 80 units drawn, then not for 1-5 frames, then drawn (LOD byte +0x108; TECHNICAL 15)
            static uint32_t shown[40], gone[40], blinks, near_frames, from = uint32_t(atoi(bl));
            static uint64_t last = 0;
            if (board->frame != last && board->frame >= from) {
                last = board->frame;
                const float px = m3::drive_busf(*board, 0x501080 + 0x1C), pz = m3::drive_busf(*board, 0x501080 + 0x24);
                for (uint32_t k = 1; k < 40; k++) {
                    const uint32_t c = 0x501080 + k * 0x1000;
                    const float dx = m3::drive_busf(*board, c + 0x1C) - px, dz = m3::drive_busf(*board, c + 0x24) - pz;
                    const bool on = board->ram[c + 0x108] != 0, near = dx * dx + dz * dz < 80.f * 80.f;
                    // the section test 0x54B9C: the camera's section (view object [0x7379C8] +6, a quad, through e10) in the car's row (+0x10)
                    const uint32_t quad = m3::drive_bus32(*board, m3::drive_bus32(*board, 0x7379C8) + 4) & 0xFFFF;
                    const uint32_t sec = m3::drive_bus32(*board, m3::drive_bus32(*board, 0x105FA8) + 4 + 2 * quad) >> 16;
                    const bool seen = m3::drive_bus32(*board, m3::drive_bus32(*board, c + 0x10) + 4 * (sec >> 5)) >> (sec & 31) & 1;
                    if (!on && near && gone[k] == 0 && shown[k] && blinks < 10) printf("  frame %llu car %u hidden: section test %s (camera section %u)\n", (unsigned long long)board->frame, k, seen ? "passes" : "fails", sec);
                    if (on) {
                        if (gone[k] >= 1 && gone[k] <= 5 && shown[k] >= 3 && near) {
                            blinks++;
                            if (blinks <= 10) printf("blink frame %llu car %u gone %u frames, %.0f units\n", (unsigned long long)board->frame, k, gone[k], std::sqrt(dx * dx + dz * dz));
                        }
                        if (gone[k]) shown[k] = 0;
                        shown[k]++, gone[k] = 0;
                    } else if (shown[k]) gone[k]++;
                    if (near && on) near_frames++;
                }
                if (board->frame % 1000 == 0) printf("blinks by frame %llu: %u (car-frames drawn near %u)\n", (unsigned long long)board->frame, blinks, near_frames);
            }
        }
        if (static const char* ra = getenv("M3_RAM_AT"); ra) {   // debug: main RAM at these frames (comma separated) -> --out/ramFFFFF.bin
            for (const char* q = ra; *q;) {
                char* e2; const uint64_t f = strtoull(q, &e2, 0);
                if (e2 == q) break;
                if (f == board->frame) {
                    std::filesystem::create_directories(out);
                    char n[64]; snprintf(n, sizeof n, "/ram%05llu.bin", (unsigned long long)f);
                    if (FILE* fp = fopen((out + n).c_str(), "wb")) { fwrite(board->ram.data(), 1, board->ram.size(), fp); fclose(fp); }
                }
                q = *e2 == ',' ? e2 + 1 : e2;
            }
        }
        if (static const char* rp = getenv("M3_RAM_POKE"); rp) {   // debug: "F,ADDR,VALUE[,ADDR,VALUE..][;F,...]" (hex address, hex 16-bit value) written into main RAM at frame F
            static std::vector<std::vector<uint32_t>> groups = [] {
                std::vector<std::vector<uint32_t>> g(1);
                for (const char* q = rp; *q;) {
                    char* e2; g.back().push_back(uint32_t(strtoul(q, &e2, g.back().empty() ? 10 : 16)));
                    if (e2 == q) break;
                    if (*e2 == ';') g.emplace_back();
                    q = *e2 == ',' || *e2 == ';' ? e2 + 1 : e2;
                }
                return g;
            }();
            for (auto& v : groups)
                if (!v.empty() && board->frame == v[0])
                    for (size_t i = 1; i + 1 < v.size(); i += 2)
                        if (v[i] + 1 < board->ram.size()) { board->ram[v[i]] = uint8_t(v[i + 1] >> 8); board->ram[v[i] + 1] = uint8_t(v[i + 1]); }
        }
        if (getenv("M3_STATE_AT") && board->frame == strtoull(getenv("M3_STATE_AT"), nullptr, 0)) {   // debug
            auto& c = board->cpu;
            printf("state at frame %llu: cycles %llu tb %llx frac %u dec %08x pend %d irq %d msr %08x pc %08x lr %08x ctr %08x cr %08x dma_busy %llu wake %llu\n",
                   (unsigned long long)board->frame, (unsigned long long)c.cycles, (unsigned long long)c.s.tb, c.tb_frac, c.s.dec, c.dec_pending,
                   c.irq_line, c.s.msr, c.s.pc, c.s.lr, c.s.ctr, c.s.cr, 0ull, (unsigned long long)c.wake_at);
            for (int r = 0; r < 32; r++) printf("%08x%c", c.s.r[r], r % 8 == 7 ? '\n' : ' ');
        }
        if (board->frame >= insn_hist_from) board->cpu.insn_samples = &insns;
        if (board->frame >= pc_hist_from) { board->pc_samples = &pcs; if (getenv("M3_PC_FILE")) { pcs.push_back(0xffffffffu); pcs.push_back(0xffffffffu); board->pc_samples_cycles = true; } }
        board->run_frame();
        dome_choice.frame(board->ram.data(), board->inputs.in2);
        static const bool print_mode = getenv("M3_PRINT_MODE") != nullptr;   // debug: PE's game mode / submode (0x105005 / 0x105006) when they change
        if (print_mode) {
            static uint16_t last = 0xffff;
            const uint16_t now = uint16_t(board->ram[0x105005] << 8 | board->ram[0x105006]);
            if (now != last) printf("mode %llu %02x %02x\n", (unsigned long long)board->frame, now >> 8, now & 0xff);
            last = now;
        }
        static const bool print_close = getenv("M3_PRINT_CLOSE") != nullptr;   // debug: pairs of cars within 2.5 (x, z) of each other
        if (print_close) {
            static std::vector<float> pl, last;
            m3::bowling::car_places(*board, pl, last);
            for (size_t a = 0; a < pl.size() / 6; a++)
                for (size_t c = a + 1; c < pl.size() / 6; c++) {
                    const float dx = pl[c * 6] - pl[a * 6], dz = pl[c * 6 + 2] - pl[a * 6 + 2], d = std::sqrt(dx * dx + dz * dz);
                    if (d < 2.5f && std::fabs(pl[c * 6 + 1] - pl[a * 6 + 1]) < 3) printf("close %llu car %zu %zu d %.2f\n", (unsigned long long)board->frame, a, c, d);
                }
        }
        if (scud_course >= 0) {
            static std::vector<uint8_t> scud_rom = read_file("data/scudplus/crom.bin");
            static std::vector<uint8_t> crom0 = board->crom;   // Daytona's own, to check the undo
            const int was = scud_hook.racing();
            const bool sel = scud_hook.at_select;
            static bool hid = false;   // the last frame's unseen()
            if (scud_off >= 0 && long(board->frame) >= scud_off) scud_hook.ask = false;
            scud_hook.frame(*board, [&](int n, m3::scud_graft::Graft& g) {
                std::string e;
                if (auto& d2 = m3::d2_board(*board); !d2.race_music.present() && d2.race_music.load("data/scudplus")) d2.race_music.reset();   // its race tunes
                if (m3::scud_graft::make(board->crom, scud_rom, n, g, e)) return true;
                fprintf(stderr, "%s\n", e.c_str());
                return false;
            });
            m3::d2_board(*board).special_sounds(*board, "data/scudplus", scud_hook.special_now(*board) >= 0, scud_hook.sounds);   // SB's special: Scud's sound board
            if (scud_hook.asking) {
                printf("frame %llu: Daytona's course select: Scud course %d chosen\n", (unsigned long long)board->frame, scud_course);
                scud_hook.choose(scud_course, scud_mirror);
            }
            if (scud_hook.at_select && !sel)
                printf("frame %llu: Daytona's course select (%s)\n", (unsigned long long)board->frame, scud_hook.ask ? "ours asks" : "Daytona's own");
            if (!scud_hook.at_select && sel)
                printf("frame %llu: Daytona's course select left\n", (unsigned long long)board->frame);
            if (hid && !scud_hook.unseen())
                printf("frame %llu: Daytona's select gone (the window shows the game again)\n", (unsigned long long)board->frame);
            hid = scud_hook.unseen();
            if (scud_hook.racing() != was)
                printf("frame %llu: %s\n", (unsigned long long)board->frame,
                       scud_hook.racing() >= 0 ? ("Scud course " + std::to_string(scud_hook.racing()) + " grafted in" + (scud_hook.graft.levels.empty() ? std::string() : ", " + std::to_string(scud_hook.graft.levels.size()) + " cells where its road passes over itself")).c_str()
                       : board->crom == crom0 ? "Daytona's BEGINNER back (ROM as before)" : "Daytona's BEGINNER back, ROM DIFFERS");
        }
        // SUPER BEGINNER's bowling pins (scud_bowling.h): while that Scud course is raced
        {
            const bool was_on = bowling_on;
            bowling_on = scud_course >= 0 && scud_hook.racing() == m3::bowling::COURSE && !getenv("M3_NO_BOWLING");
            if (bowling_on && !was_on) bowling.reset();   // a new game each time it is raced
            if (bowling_on && !bowling.art && !dome.hud_art.empty()) bowling.art = std::make_shared<const std::vector<uint32_t>>(dome.hud_art);   // Scud's pin map art
            if (bowling_on && !hit_art && !dome.hit_art.empty()) hit_art = std::make_shared<const std::vector<uint32_t>>(dome.hit_art);   // the tank's hit row (plan step 5g)
            if (bowling_on && scud_hook.toy_kinds.empty()) scud_hook.toy_kinds = dome.toy_kinds;
            if (bowling_on) bowling.frame(*board);
        }
        static const int progress = getenv("M3_PROGRESS") ? atoi(getenv("M3_PROGRESS")) : 0;   // debug: every N frames
        if (progress && board->frame % progress == 0)
            printf("frame %llu: 3D frames %llu, DMA runs %llu, pc %08x\n", (unsigned long long)board->frame,
                   (unsigned long long)board->real3d.frames, (unsigned long long)board->dma_runs, board->cpu.s.pc);
        if (brk.hit) { printf("stopped in frame %llu\n", (unsigned long long)board->frame); frames = f + 1; break; }   // the summary counts the frames run
        if (!wav_path.empty()) wav.insert(wav.end(), board->audio.begin(), board->audio.end());
        board->audio.clear();
        uint64_t fr = board->frame;
        if (gpu_shots && board->frame_3d_ready) {
            std::swap(prev_scene, scene);
            if (getenv("M3_SECTIONS")) m3::scene_sections((long long)board->frame >= sections_from ? &sections : nullptr);
            m3::RaceExtras& rx = m3::race_extras(scene);   // Daytona's additions to the walk: the pack, toys, the car shadow (race_extras.h)
            rx.st = &race_state;
            if (use_dome) rx.pack = (scud_course >= 0 ? scud_hook.racing() >= 0 : dome_choice.dome(!dome_outdoor)) ? &dome : nullptr;
            scene.recolour.clear();   // PE's select corners blue: the dome chosen, a special car asked
            if (use_dome && dome_choice.blue) scene.recolour.push_back({m3::PE_SELECT_CORNERS, 0x0000ff});
            if (scud_hook.special_asked(*board)) scene.recolour.push_back({m3::PE_CAR_CORNERS, 0x0000ff});
            rx.objects.clear();
            rx.objects_hide = 0;
            if (bowling_on) { bowling.objects(rx.objects); rx.objects_hide = m3::bowling::PIN_NODE; }
            if (rx.pack) rx.pack->track_at(board->frame, rx.objects);   // SB's cat and rat, on their own clock
            rx.toy_cars.clear();
            rx.toy_lifts.clear();
            static const bool no_toys = getenv("M3_NO_TOYS") != nullptr;   // debug: Daytona's own AI cars on SB
            static std::vector<float> toy_last, lift_last;
            if (bowling_on && !no_toys) { m3::bowling::car_places(*board, rx.toy_cars, toy_last); m3::bowling::car_lifts(*board, rx.toy_lifts, lift_last); }
            else { toy_last.clear(); lift_last.clear(); }   // SB's toys in place of the AI cars
            static std::vector<float> player_last;   // the player's car's place at the last picture (its shadow)
            if (board->cfg.step >= 0x20) m3::bowling::car_places(*board, rx.player_car, player_last, 1);
            else { rx.player_car.clear(); player_last.clear(); }
            scene.mirror = scud_hook.mirrored(*board);
            scene.map_node = m3::PE_MAP_NODE;   // PE's HUD map: flipped about its own middle in a mirrored race
            rx.player_toy = no_toys ? -1 : scud_hook.special_drawn(*board);
            rx.player_toy_goal = board->ram[0x105005] >= 0x12;   // GOAL! on: the orbit round the toy pushed out
            scud_hook.lap_board(*board, rx.board_done, rx.board_laps);   // Scud's LED lap board (bug 24)
            rx.board_frame = board->frame;
            rx.player_boost = rx.player_toy >= 0 && scud_hook.boosting();
            if (rx.pack && rx.player_toy >= 0 && scud_hook.sp.shell.live) {   // the tank's shell (plan step 5c)
                const auto& sh = scud_hook.sp.shell;
                rx.pack->shells_at({sh.p[0], sh.p[1], sh.p[2], sh.v[0], sh.v[1], sh.v[2]}, rx.objects);
            }
            scene.build(board->real3d);
            board->frame_3d_ready = false;
            if (getenv("M3_PRINT_VANISH")) {   // debug: models of the main view gone since the scene before, by where they were (x/w of their origin)
                std::unordered_map<uint64_t, int> now;
                for (const auto& in : scene.instances) now[in.key]++;
                for (const auto& in : prev_scene.instances) {
                    if (in.viewport >= prev_scene.viewports.size()) continue;
                    const auto& v = prev_scene.viewports[in.viewport];
                    if (v.w < 400 || v.priority == 3) continue;
                    if (now.count(in.key) && now[in.key]-- > 0) continue;
                    float w = -in.m[3][2];
                    if (w < 1.0f) continue;
                    fprintf(stderr, "vanish frame %llu: x %.2f y %.2f w %.1f model %06x\n", (unsigned long long)board->frame,
                            double(in.m[3][0] * v.sx * 0.5f / w), double(in.m[3][1] * v.sy * 0.5f / w), double(w), unsigned(in.key & 0xffffff));
                }
            }
        }
        if (shots.count(fr) || (shot_every && fr % shot_every == 0)) take_shot(fr);
        if (mem_every && fr % mem_every == 0) {   // one line, MB: frame rss heap_used heap_free heap_mmap code blocks; t: seconds since the start (speed per interval)
            const plat::MemUse m = plat::mem_use();
            const auto mb = [](int64_t b) { return b < 0 ? -1.0 : double(b) / (1 << 20); };
            printf("mem %llu t %.2f rss %.1f heap %.1f free %.1f mmap %.1f code %.2f blocks %llu asked %llu inval %llu\n",
                   (unsigned long long)fr, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), mb(m.rss), mb(m.heap_used), mb(m.heap_free), mb(m.heap_mmap), mb(int64_t(rec::code_bytes())),
                   (unsigned long long)(board->jit ? board->jit->blocks_ready : 0), (unsigned long long)(board->jit ? board->jit->blocks_asked : 0),
                   (unsigned long long)(board->jit ? board->jit->invalidations : 0));
            fflush(stdout);
        }
        if (!logo_path.empty() && fr == ui::logo_frame(board->cfg.set)) {   // --logo: the menu's logo from the title screen
            std::vector<uint32_t> px;
            int lw = 0, lh = 0;
            auto t = std::chrono::steady_clock::now();
            if ((ui::logo_is_3d(board->cfg.set) ? ui::capture_logo(gpu, [&](m3::VkRenderer& g) { g.draw(&scene, &board->real3d, nullptr); }, px, lw, lh)
                                                 : ui::make_tile_logo(*board, px, lw, lh))
                && write_png(logo_path.c_str(), px.data(), lw, lh, true))
                printf("logo: %s (%dx%d, %.2f s)\n", logo_path.c_str(), lw, lh, std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
            else fprintf(stderr, "logo: not on the screen at frame %llu\n", (unsigned long long)fr);
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (tc.f) fclose(tc.f);
    if (!dump_ram.empty())
        if (FILE* f = fopen(dump_ram.c_str(), "wb")) { fwrite(board->ram.data(), 1, board->ram.size(), f); fclose(f); }
    if (!save.empty()) { plat::make_dir(save); board->save_nvram(save); }
    if (getenv("M3_CODE_MAP")) {
        // runs of executed RAM words (gaps under 64 bytes joined), the RAM words changed since first run, ROM lines
        FILE* f = fopen(getenv("M3_CODE_MAP"), "w");
        uint32_t words = 0, changed = 0, start = ~0u, last = 0;
        for (uint32_t w = 0; w < cmap.seen.size(); w++) {
            if (!cmap.seen[w]) continue;
            words++;
            uint32_t now = (uint32_t(board->ram[w * 4]) << 24) | (board->ram[w * 4 + 1] << 16) | (board->ram[w * 4 + 2] << 8) | board->ram[w * 4 + 3];
            if (now != cmap.first[w]) { changed++; if (changed < 20) fprintf(f, "changed at end %08x\n", w * 4); }
            if (start != ~0u && w * 4 - last > 64) { fprintf(f, "ram %08x-%08x\n", start, last + 3); start = ~0u; }
            if (start == ~0u) start = w * 4;
            last = w * 4;
        }
        if (start != ~0u) fprintf(f, "ram %08x-%08x\n", start, last + 3);
        fprintf(f, "ram words run %u, changed at end %u, changed while running %llu; rom 256-byte lines %zu\n", words, changed, (unsigned long long)cmap.n, cmap.rom.size());
        for (uint32_t l : cmap.rom) fprintf(f, "rom %08x\n", l);
        fclose(f);
    }
    printf("%llu frames in %.1f s (%.0f%% of real time); pc %08x; 3D frames %llu (last at %llu); "
           "Real3D DMA runs %llu, words %llu; 315-5881 reads %llu; unknown reads %llu, writes %llu\n",
           (unsigned long long)frames, secs, 100.0 * frames / m3::Model3::FRAME_HZ / secs, board->cpu.s.pc,
           (unsigned long long)frames_3d, (unsigned long long)last_3d, (unsigned long long)board->dma_runs,
           (unsigned long long)board->dma_words, (unsigned long long)board->crypt_reads,
           (unsigned long long)board->unknown_reads, (unsigned long long)board->unknown_writes);
    if (!io_hist.empty()) {
        std::vector<std::pair<uint64_t, uint32_t>> v;
        for (auto& [p, n] : io_hist) v.push_back({n, p});
        std::sort(v.rbegin(), v.rend());
        printf("device accesses by 4 KB page:");
        for (size_t i = 0; i < v.size() && i < 12; i++) printf(" %08x %s %llu", v[i].second & ~1u, v[i].second & 1 ? "r" : "w", (unsigned long long)v[i].first);
        printf("\n");
    }
    if (board->jit) {
        auto& j = *board->jit;
        printf("recompiler: %.1f%% of the instructions run translated; blocks asked %llu, ready %llu, dropped %llu, "
               "invalidations %llu, from the cache %llu, compile %.2f s",
               100.0 * double(board->cpu.native_insns) / double(std::max<uint64_t>(board->cpu.cycles - board->cpu.poll_skipped, 1)),
               (unsigned long long)j.blocks_asked, (unsigned long long)j.blocks_ready, (unsigned long long)j.blocks_dropped,
               (unsigned long long)j.invalidations, (unsigned long long)j.from_cache, j.compile_seconds);
        auto& c = board->cpu;
        printf("; calls %llu (%.1f instructions each), linked %llu (%.1f%%)", (unsigned long long)c.native_calls, double(c.native_insns) / double(std::max<uint64_t>(c.native_calls, 1)),
               (unsigned long long)c.native_links, 100.0 * double(c.native_links) / double(std::max<uint64_t>(c.native_calls, 1)));
        printf("; device accesses translated %llu; interpreted: after a stop %llu, untranslated %llu, cold %llu, no room %llu",
               (unsigned long long)c.native_io, (unsigned long long)c.interp_forced, (unsigned long long)c.interp_never, (unsigned long long)c.interp_cold,
               (unsigned long long)c.interp_budget);
        if (board->cpu.native_checking) printf("; checked %llu, failed %llu", (unsigned long long)j.checked, (unsigned long long)j.check_failures);
        printf("\n");
    }
    printf("poll loops skipped: %.1f%% of the CPU's cycles\n", 100.0 * double(board->cpu.poll_skipped) / double(std::max<uint64_t>(board->cpu.cycles, 1)));
    if (!insns.empty()) {
        // by 256-byte block (a function or loop), the 20 busiest
        std::map<uint32_t, uint64_t> h;
        for (uint32_t p : insns) h[p & ~0xffu]++;
        std::vector<std::pair<uint64_t, uint32_t>> v;
        for (auto& [p, n] : h) v.push_back({n, p});
        std::sort(v.rbegin(), v.rend());
        printf("instructions run by 256-byte block (%zu samples, %zu blocks):\n", insns.size(), v.size());
        double cum = 0;
        for (size_t i = 0; i < v.size() && i < 20; i++) {
            cum += 100.0 * double(v[i].first) / double(insns.size());
            printf("  %08x %5.1f%% (%5.1f%%)\n", v[i].second, 100.0 * double(v[i].first) / double(insns.size()), cum);
        }
    }
    if (!pcs.empty() && getenv("M3_PC_FILE")) {   // debug: the samples themselves (with the frame in the high bits? no: one u32 each)
        FILE* f = fopen(getenv("M3_PC_FILE"), "wb");
        if (f) { fwrite(pcs.data(), 4, pcs.size(), f); fclose(f); }
    }
    if (!pcs.empty()) {
        std::map<uint32_t, uint64_t> h;
        for (uint32_t p : pcs) h[p]++;
        std::vector<std::pair<uint64_t, uint32_t>> v;
        for (auto& [p, n] : h) v.push_back({n, p});
        std::sort(v.rbegin(), v.rend());
        printf("PC at slice ends (%zu samples):", pcs.size());
        for (size_t i = 0; i < v.size() && i < 16; i++) printf(" %08x %.1f%%", v[i].second, 100.0 * double(v[i].first) / double(pcs.size()));
        printf("\n");
    }
    if (board->dsb.present())
        printf("DSB2: serial bytes %llu, plays %llu, stops %llu, MPEG frames %llu, last %06x-%06x\n",
               (unsigned long long)board->dsb.bytes_in, (unsigned long long)board->dsb.plays, (unsigned long long)board->dsb.stops,
               (unsigned long long)board->dsb.frames_decoded, board->dsb.last_start, board->dsb.last_end);
    if (board->dsbz.present())
        printf("DSBZ80: serial bytes %llu, plays %llu, stops %llu, loops %llu, MPEG frames %llu, last %06x-%06x\n",
               (unsigned long long)board->dsbz.bytes_in, (unsigned long long)board->dsbz.plays, (unsigned long long)board->dsbz.stops,
               (unsigned long long)board->dsbz.loops, (unsigned long long)board->dsbz.frames_decoded, board->dsbz.last_start, board->dsbz.last_end);
    if (!wav_path.empty()) {
        FILE* w = fopen(wav_path.c_str(), "wb");
        if (w) {
            uint32_t bytes = uint32_t(wav.size() * 2), rate = 44100, brate = rate * 4;
            auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, w); };
            auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, w); };
            fwrite("RIFF", 1, 4, w); u32(36 + bytes); fwrite("WAVEfmt ", 1, 8, w); u32(16); u16(1); u16(2);
            u32(rate); u32(brate); u16(4); u16(16); fwrite("data", 1, 4, w); u32(bytes);
            fwrite(wav.data(), 2, wav.size(), w);
            fclose(w);
            printf("sound: %s (%.1f s)\n", wav_path.c_str(), double(wav.size()) / 2 / 44100);
        }
    }
    printf("comm board: host accesses %llu, 68000 %s, status %04x %04x, 68000 RAM words set %d\n",
           (unsigned long long)board->comm.host_accesses, board->comm.cpu_reset ? "held in reset" : "released",
           board->comm.status0, board->comm.status1,
           int(std::count_if(board->comm.m68k_ram.begin(), board->comm.m68k_ram.end(), [](uint16_t w) { return w != 0; })));
    for (auto& u : board->unknown_pages)
        printf("  unmapped %08x-%08x: %llu accesses (first %08x, pc %08x)\n", u.page, u.page + 0xffff,
               (unsigned long long)u.count, u.first_addr, u.first_pc);
    if (gpu_shots) gpu.shutdown();
    if (const char* sf = getenv("M3_SECTIONS")) {   // stage 9 study: the static nodes the frames reached (vp node frames)
        if (FILE* f = fopen(sf, "w")) {
            for (auto& [k, n] : sections) fprintf(f, "%06x %06x %u\n", unsigned(k >> 32), unsigned(k & 0xffffff), n);
            fclose(f);
            printf("sections: %zu in %s\n", sections.size(), sf);
        }
    }
    if (!board->crom_touch.empty()) {   // M3_CROM_LOG: the first frame each 4 KB page of crom_bank.bin was read (u32 each, frame + 1)
        std::string p = out + "/crom_touch.bin";
        if (FILE* f = fopen(p.c_str(), "wb")) { fwrite(board->crom_touch.data(), 4, board->crom_touch.size(), f); fclose(f); printf("banked ROM pages read: %s\n", p.c_str()); }
    }
    return 0;
}
