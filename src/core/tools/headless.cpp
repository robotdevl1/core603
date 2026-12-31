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
//   --pipe FROM-UNTIL[,..] "COMMAND"  those frames' pictures raw into a command
//               (picture_pipe.h); no PNGs of them
//   shots: the 2D layers drawn in software (no 3D yet), out/f<frame>.png
#include "../app/game_module.h"
#include "../app/headless.h"
#include "../app/ram_poke.h"
#include "../ui/frontend.h"   // ui::ProgramText: the program's names
#include "../board/model3.h"
#include "../sound/limiter.h"
#include "../platform/app_name.h"
#include "../platform/fs.h"
#include "../platform/env.h"
#include "../recomp/jit.h"
#include "../platform/threads.h"
#include "../video/tilegen.h"
#include "../video/scene.h"
#include "../video/vk_renderer.h"
#include "../ui/logo.h"
#include "../ui/game_font.h"
#include "../ui/title_picture.h"
#include "image.h"
#include "press.h"
#include "picture_file.h"
#include "picture_pipe.h"
#include "../video/wide_layout.h"
#include "../board/romset_import.h"
#include <filesystem>
#include <fstream>
#include <iterator>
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

using m3::dump_picture;
using m3::load_picture;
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
void usage(app::HeadlessGame* hg, const std::string& name) {
    fprintf(stderr, "%s [--data DIR] [--save DIR] [--frames N] [--shot-every K] [--shot F,..] [--out DIR]\n"
                    "            [--trace FROM:COUNT] [--log-io] [--press F-U:NAME,..] [--rtc EPOCH] [--no-sound]\n"
                    "            [--wav FILE [--volume N]] [--pc-hist FRAME] [--mem-every N]  (memory every N frames: RSS, heap, code)\n"
                    "            [--gpu [WxH]] [--wide]  (shots by the Vulkan renderer, 2D + 3D, no window)\n"
                    "            [--pipe FROM-UNTIL[,..] COMMAND]  (these frames raw, RGBA, into the command, one run of it a range;\n"
                    "             {size} {rate} {from} {until} filled in: ffmpeg -f rawvideo -pix_fmt rgba -s {size} -r {rate} -i - clip{from}.mp4)\n"
                    "            [--dump-3d]  (with each shot: the picture's memories, fNNNNN.pic)\n"
                    "            [--mame-tint]  (textures tinted by MAME's rule, not Supermodel's)\n"
                    "            [--bloom | --no-bloom]  (the glow round lamps, flames and glints; off by default)\n"
                    "            [--motion-blur 0|1|2]  (the road and scenery blurred by speed: off, low, high)\n"
                    "            [--arcade-pieces DIR]  (the menus' font.png, title.scene and title.png at --gpu's size; nothing else run)\n"
                    "            [--from-3d FILE.pic]  (draw that frame again: no game run; --variants works)\n"
                    "            [--variants]  (with each shot: every viewport alone, _vpN; back faces kept, _nocull)\n"
                    "            [--dump-ram FILE] [--break PC[:rN>HEX]] [--watch PC[:rN>HEX|:rN=HEX][@FRAME]]\n"
                    "            [--import ROOT [ZIP|DIR...]]  (the zips (default roms/, then EmuDeck's, MAME's... folders by name) into ROOT/<set>/, TECHNICAL 16; the last option)\n"
                    "            [--version]\n%s", name.c_str(), hg ? hg->usage().c_str() : "");
}
}

static std::unordered_map<uint64_t, uint32_t> sections;   // M3_SECTIONS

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

int app::headless(GameModule& game, int argc, char** argv) {
    m3::roms::use_table(game.romsets());   // the game's sets (the import, the boards' romset.json)
    plat::app_name() = game.name();   // the Vulkan app's name
    game.register_looks();   // the sets' logo, font and title picture frames (arcade_look.h)
    struct NoGame : HeadlessGame { ui::LogoBoard logo_board() override { return {}; } };
    static NoGame no_game;
    HeadlessGame* hg = game.headless() ? game.headless() : &no_game;   // the game's part (headless.h)
    const long long sections_from = getenv("M3_SECTIONS_FROM") ? atoll(getenv("M3_SECTIONS_FROM")) : 0;
    std::string data = "data/" + game.sets().at(0).set, save, out = "out/headless", press_s;
    uint64_t mem_every = 0;   // --mem-every N: a memory line every N frames (the memory-growth plan)
    uint64_t frames = 600, shot_every = 0, trace_from = 0, trace_count = 0;
    std::set<uint64_t> shots;
    m3::PicturePipe pipe;
    bool log_io = false, sound = true;
    int mblur_opt = 0;   // --motion-blur
    bool bloom_opt = false;   // --bloom / --no-bloom
    std::string wav_path;            // --wav: the mixed sound (44.1 kHz stereo) to a file
    int volume = 100;       // --volume N: the window's Volume on the --wav (above 100: the limiter)
    int music_vol = 100, sfx_vol = 100, engine_vol = -1, voice_vol = -1;   // --music-volume / --sfx-volume / --engine-volume / --voice-volume N: the window's sliders (0..200)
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
    int gpu_w = 992, gpu_h = 768;
    long long rtc = 946684800; // fixed clock: 2000-01-01, runs repeat exactly
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) { usage(hg, game.program_text().headless); exit(2); } return argv[++i]; };
        if (a == "--version") { printf("%s %s\n", game.name().c_str(), game.version().c_str()); return 0; }
        else if (a == "--data") data = next();
        else if (a == "--save") save = next();
        else if (a == "--frames") frames = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--mem-every") mem_every = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--shot-every") shot_every = strtoull(next().c_str(), nullptr, 0);
        else if (a == "--shot") { std::string v = next(); for (char* p = v.data(); *p;) { shots.insert(strtoull(p, &p, 0)); if (*p == ',') p++; } }
        else if (a == "--pipe") {
            if (!m3::parse_ranges(next(), pipe.ranges)) { fprintf(stderr, "--pipe: FROM-UNTIL[,FROM-UNTIL..], in order, then the command\n"); return 2; }
            pipe.command = next();
            static_assert(m3::Model3::FRAME_HZ * 2173 > 124999.99 && m3::Model3::FRAME_HZ * 2173 < 125000.01);
            pipe.rate = "125000/2173";   // Model3::FRAME_HZ, exactly
        }
        else if (a == "--out") out = next();
        else if (a == "--trace") { std::string v = next(); sscanf(v.c_str(), "%llu:%llu", (unsigned long long*)&trace_from, (unsigned long long*)&trace_count); }
        else if (a == "--log-io") log_io = true;
        else if (a == "--press") press_s = next();
        else if (a == "--rtc") rtc = atoll(next().c_str());
        else if (a == "--no-sound") sound = false;
        else if (a == "--bloom") bloom_opt = true;   // the glow round the brightest things (TECHNICAL 5d "Bloom"); off unless asked, as in the window
        else if (a == "--motion-blur") mblur_opt = atoi(next().c_str());   // 0 off, 1 low, 2 high (TECHNICAL 5t)
        else if (a == "--no-bloom") bloom_opt = false;
        else if (a == "--mame-tint") m3::scene_tint_all = false;   // textures tinted by MAME's rule (TECHNICAL.md 5 "Decals")
        else if (a == "--wav") wav_path = next();
        else if (a == "--volume") volume = atoi(next().c_str());
        else if (a == "--music-volume") music_vol = atoi(next().c_str());
        else if (a == "--sfx-volume") sfx_vol = atoi(next().c_str());
        else if (a == "--engine-volume") engine_vol = atoi(next().c_str());
        else if (a == "--voice-volume") voice_vol = atoi(next().c_str());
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
        else if (a == "--import") {   // stage 12: the player's zips -> ROOT/<set>/, as the window does (romset_import.h)
            std::string root = next();
            std::vector<std::string> paths(argv + i + 1, argv + argc);
            // none given: roms/, then the other programs' folders (as the window)
            const bool dflt = paths.empty();
            if (dflt && std::filesystem::is_directory("roms")) paths.push_back("roms");   // a missing roms/ is no error
            return import_roms(root, paths, dflt ? m3::roms::common_folders() : std::vector<std::string>{});
        }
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
        else if (!hg->arg(a, next)) { usage(hg, game.program_text().headless); return 2; }
    }
    if (const int r = hg->job(out); r >= 0) return r;   // the game's jobs in place of a run (makers, checks)
    auto board = std::make_unique<m3::Model3>();
    game.attach(*board);   // the game's hooks on the board (board_hooks.h)
    g_board = board.get();
    std::string err;
    if (!board->load(data, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (!save.empty()) board->load_nvram(save);
    // a new EEPROM made LINK ID SINGLE first (as the window; M3_NEW_EEPROM=1: left as the game makes it, MASTER)
    if (!getenv("M3_NEW_EEPROM") && board->hooks && !board->hooks->settings_written(board->eeprom)) {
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
    board->engine_volume = engine_vol < 0 ? -1.0f : float(engine_vol) / 100.0f;
    board->voice_volume = voice_vol < 0 ? -1.0f : float(voice_vol) / 50.0f;   // as the slider: 50 the game's gain
    if (!hg->before_power(*board)) return 1;   // the game's settings poked, a link gathered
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
    // debug: which commands make a sound (TECHNICAL 6 "The list of effects"): M3_SOUND_SCAN="SETUP|FIRST-LAST", banks in hex:
    // the board alone hears A0 bank n, n 0-7F, one after another; a line each that sounds: its peak, its length (up to 8 s, "goes on")
    if (const char* sc = getenv("M3_SOUND_SCAN")) {
        std::vector<uint8_t> setup;
        char* e = const_cast<char*>(sc);
        while (*e && *e != '|') { char* q; const long x = strtol(e, &q, 16); if (q == e) e++; else { setup.push_back(uint8_t(x)); e = q; } }
        unsigned lo = 0x11, hi = 0x12;
        if (*e == '|') sscanf(e + 1, "%x-%x", &lo, &hi);
        const int chunk = 882;   // 20 ms
        std::vector<int16_t> pcm;
        auto fresh = [&] { board->sound.start_alone(setup); for (int i = 0; i < 65; i++) { pcm.clear(); board->sound.run(chunk, pcm); } };
        fresh();
        for (unsigned bank = lo; bank <= hi; bank++)
            for (unsigned n = 0; n < 0x80; n++) {
                for (unsigned c : {0xA0u, bank, n}) board->sound.from_main(uint8_t(c));
                int peak = 0, last = -1, i = 0;
                for (; i < 400 && i - std::max(last, 0) < 25; i++) {
                    pcm.clear();
                    board->sound.run(chunk, pcm);
                    int p = 0;
                    for (int16_t v : pcm) p = std::max(p, std::abs(int(v)));
                    if (p > 40) last = i;
                    peak = std::max(peak, p);
                }
                if (last >= 0) printf("sound %02x %02x peak %5d %s%.2f s\n", bank, n, peak, i >= 400 ? "goes on, " : "", (last + 1) * 0.02), fflush(stdout);
                if (i >= 400) fresh();
            }
        fflush(stdout);
        return 0;
    }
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
    if (!hg->start(*board, gpu, scene, prev_scene)) return 1;   // the game's packs (the dome, a Scud course)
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
        gpu.set_layout(game.wide_layout());   // the game's widescreen layout (wide_layout.h)
        if (getenv("M3_NO_SPREAD")) rs.game_layout = false;   // debug: the HUD left where the arcade draws it
        if (getenv("M3_ZOOM")) rs.zoom = float(atof(getenv("M3_ZOOM")));   // debug: RenderSettings::zoom
        rs.bloom = bloom_opt;
        rs.motion_blur = mblur_opt;
        gpu.set_output(rs);
        printf("GPU: %s (%s)%s, shots %dx%d%s\n", gpu.device_name.c_str(), gpu.driver_info.c_str(), gpu.vulkan11() ? " (Vulkan 1.1: render passes)" : "", gpu_w, gpu_h, wide ? " widescreen" : "");
    }
    if (!arcade_dir.empty()) {
        // --arcade-pieces DIR: what the window's PREPARE makes for the menus'
        // arcade look (the logo's run on a board of its own: font.png,
        // title.scene), then title.png drawn from the file at --gpu's size
        auto t = std::chrono::steady_clock::now();
        ui::LogoSource src;
        if (!ui::run_to_logo(hg->logo_board(), data, src, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
        const double run_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
        plat::make_dir(arcade_dir);
        if (!src.font.empty() && ui::save_game_font(arcade_dir, src.font))
            printf("font: %s/font.png\n", arcade_dir.c_str());
        else fprintf(stderr, "font: not made\n");
        const std::string ts = ui::title_scene_path(arcade_dir);
        if (!src.title || !ui::save_title_scene(ts, *src.title, src.title_sheet0, src.title_sheet1, err)) { fprintf(stderr, "title: %s\n", src.title ? err.c_str() : "not drawn"); return 1; }
        m3::Scene ttl;
        std::vector<uint16_t> s0, s1, px16;
        if (!ui::load_title_scene(ts, ttl, s0, s1)) { fprintf(stderr, "title: %s not read back\n", ts.c_str()); return 1; }
        std::vector<uint32_t> px;
        t = std::chrono::steady_clock::now();
        int layers = 1;
        ui::TitleLight light;   // (moving water: title.png is then the split picture, its water not drawn; in layers: one under the other)
        if (!ui::draw_title_picture(gpu, ttl, s0, s1, gpu_w, gpu_h, board->cfg.set, px, light, layers)) { fprintf(stderr, "title: not drawn\n"); return 1; }
        const double draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        write_png((arcade_dir + "/title.png").c_str(), px.data(), gpu_w, gpu_h * layers);
        printf("title: %s (%zu+%zu vertices), %s/title.png %dx%d; run %.1f s, drawn in %.0f ms\n", ts.c_str(), ttl.opaque.size(), ttl.alpha.size(),
               arcade_dir.c_str(), gpu_w, gpu_h, run_s, draw_ms);
        return 0;
    }
    uint64_t last_3d = 0, frames_3d = 0;
    board->on_3d_frame = [&]() { frames_3d++; last_3d = board->frame; };
    // a frame's picture: into --pipe's command, or its PNG
    auto put_picture = [&](uint64_t fr, const char* name, int w, int h) {
        if (pipe.wants(fr)) pipe.put(fr, rgba.data(), w, h);
        else write_png(name, rgba.data(), w, h);
    };
    auto take_shot = [&](uint64_t fr) {
        char name[512];
        snprintf(name, sizeof name, "%s/f%05llu.png", out.c_str(), (unsigned long long)fr);
        if (gpu_shots) {
            int lw = gpu.layer_width();   // (M3_MAX_ASPECT: RenderSettings::max_aspect, debug)
            below.assign(size_t(lw) * 384, 0);
            above.assign(size_t(lw) * 384, 0);
            uint8_t moving[384] = {};
            const uint32_t* overlay = nullptr;
            if (!getenv("M3_NO_LAYERS")) {  // debug: the 3D alone
                m3::TileGen::draw(*board, false, below.data(), lw);
                hg->below(*board, scene, below.data(), lw);   // the game's (SB's sky)
                m3::TileGen::draw(*board, true, above.data(), lw, moving);
                overlay = hg->overlay(*board, lw);   // the game's layer over all (SB's bowling)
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
            gpu.set_layers(below.data(), above.data(), lw, moving, overlay);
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
            if (gpu.motion_blur() && m3::scene_between(prev_scene, scene, getenv("M3_SMOOTH_T") ? float(atof(getenv("M3_SMOOTH_T"))) : 1.0f, between, true)) shown = &between;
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
                std::string by_pass;   // (the first picture left out, as in the mean)
                for (int p = 0; p + 1 < m3::VkRenderer::GT_MARKS; p++) {
                    char t[64];
                    snprintf(t, sizeof t, "%s%s %.2f", p ? ", " : "", m3::VkRenderer::GPU_PASS[p], gpu.gpu_pass_mean(p));
                    by_pass += t;
                }
                if (const double g = gpu.gpu_draw_mean()) {
                    fprintf(stderr, "draw: the GPU's own time %.2f ms a picture (%d ms gaps; M3_LOG_GPU_TIME)\n", g, gap_ms);
                    fprintf(stderr, "draw: by pass: %s ms\n", by_pass.c_str());
                }
                double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / std::max(n, 1);
                fprintf(stderr, "draw: %.2f ms a picture (%dx%d, %s); the CPU's part %.2f ms\n", ms, gpu_w, gpu_h,
                        no_read ? "read back once" : "read back included", cpu / std::max(n, 1));
            }
            int shot_w = gpu_w, shot_h = gpu_h;
            gpu.shot_size(shot_w, shot_h);   // (M3_CRT_SCREEN)
            put_picture(fr, name, shot_w, shot_h);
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
            put_picture(fr, name, m3::TileGen::W, m3::TileGen::H);
        }
            if (dump_3d) dump_picture(*board, std::string(name, strlen(name) - 4) + ".pic");
};
    if (!from_3d.empty()) {
        // one frame's picture again, from its memories (no game run)
        if (!load_picture(*board, from_3d)) { fprintf(stderr, "%s: not a picture dump\n", from_3d.c_str()); return 1; }
        hg->from_3d(*board, scene);   // the game's additions to the walk
        if (getenv("M3_SECTIONS")) m3::scene_sections(&sections);   // the static nodes of this frame too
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
        m3::apply_presses(*board, presses, [&](const std::string& n) { return hg->press(*board, n); });
        hg->inputs(*board);   // the game's (Scud's select, the autopilot)
        if (const char* dp = getenv("M3_PRINT_DL_POINT")) {   // debug: display-list words pointing into culling words LO-HI (hex), printed when they change (bug 24: the LED board's message)
            static uint32_t lo = 0, hi = 0; static std::vector<uint32_t> seen;
            if (!hi) { sscanf(dp, "%x-%x", &lo, &hi); seen.assign(board->real3d.display_list_ram.size(), 0); }
            const auto& dl = board->real3d.display_list_ram;
            for (size_t i = 0; i < dl.size(); i++) {
                const uint32_t w = dl[i] & 0xffffff;
                if (w >= lo && w < hi && dl[i] != seen[i]) { printf("dl %llu: word %06zx -> %08x\n", (unsigned long long)board->frame, 0x800000 + i, dl[i]); seen[i] = dl[i]; }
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
        app::ram_poke(*board);   // debug: M3_RAM_POKE
        if (static const char* bp = getenv("M3_BACKUP_POKE"); bp) {   // debug: as M3_RAM_POKE, into the backup SRAM at its offset in backup.bin, the 16-bit value as that file holds it (low byte first)
            static std::vector<std::vector<uint32_t>> groups = [] {
                std::vector<std::vector<uint32_t>> g(1);
                for (const char* q = bp; *q;) {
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
                        if (v[i] + 1 < board->backup.size()) { board->backup[v[i]] = uint8_t(v[i + 1]); board->backup[v[i] + 1] = uint8_t(v[i + 1] >> 8); }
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
        hg->after_frame(*board);   // the game's (the dome's choice, Scud's courses, SB's bowling)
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
            scene.blurred = gpu.motion_blur();
            hg->scene(*board, scene);   // the game's additions to the walk (race_extras.h)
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
        if (shots.count(fr) || (shot_every && fr % shot_every == 0) || pipe.wants(fr)) take_shot(fr);
        if (pipe.failed) { fprintf(stderr, "stopped at frame %llu\n", (unsigned long long)fr); return 1; }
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
                                                 : ui::tile_logo(*board, px, lw, lh))
                && write_png(logo_path.c_str(), px.data(), lw, lh, true))
                printf("logo: %s (%dx%d, %.2f s)\n", logo_path.c_str(), lw, lh, std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
            else fprintf(stderr, "logo: not on the screen at frame %llu\n", (unsigned long long)fr);
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (tc.f) fclose(tc.f);
    pipe.close();   // (a range past --frames)
    if (!pipe.ranges.empty()) printf("pipe: %llu pictures\n", (unsigned long long)pipe.pictures);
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
        if (volume != 100) m3::Limiter(m3::SoundBoard::SAMPLE_RATE).run(wav, float(volume) / 100.0f);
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
    return pipe.failed ? 1 : 0;
}
