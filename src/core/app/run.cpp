// app::run: the core's window around a game (an app::GameModule; core split
// step 6b): SDL3 + our Vulkan renderer, the front end (a title screen and
// menus while the arcade board boots unseen behind them), the game, a pause
// menu over it. The board runs on a game thread, the picture on this one
// (TECHNICAL.md 5a, 10). Our code (MIT).
#include "core/app/game_module.h"
#include "core/app/ram_poke.h"
#include "core/board/model3.h"
#include "core/platform/fs.h"
#include "core/platform/env.h"
#include "core/recomp/jit.h"
#include "core/video/scene.h"
#include "core/video/tilegen.h"
#include "core/video/vk_renderer.h"
#include "core/sound/limiter.h"
#include "core/sound/sound_board.h"
#include "core/tools/image.h"
#include "core/tools/press.h"
#include "core/ui/canvas.h"
#include "core/ui/controls.h"
#include "core/ui/force.h"
#include "core/ui/pop.h"
#include "core/ui/frontend.h"
#include "core/ui/logo.h"
#include "core/ui/prepare.h"
#include "core/board/romset_import.h"
#include "core/ui/game_font.h"
#include "core/ui/title_picture.h"
#include <SDL3/SDL.h>
#include "core/platform/console.h"
#include "core/platform/threads.h"
#include "core/platform/gpu_driver.h"
#include "core/platform/app_name.h"
#include "core/ui/state_dump.h"
#include "core/app/roms_screen.h"
#include "core/app/scene_worker.h"
#include "core/app/slow_log.h"
#include "core/app/ui_script.h"
#include "core/app/window.h"
#include <unistd.h>   // chdir (MinGW has it too)
#include <algorithm>
#include <chrono>
#include <cctype>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>
#include <sys/stat.h>
#include <dirent.h>

namespace {

// a game's own cabinet (GameModule::actions): its keys from its action table
void usage_own_keys(const ui::ActionSet& set) {
    printf("  keys (change them in the menu's Controls, kept in SAVE/settings.ini):\n");
    for (size_t sec = 0; sec < set.sections.size(); sec++) {
        std::string line = "    " + set.sections[sec] + ":";
        for (const ui::ActionDef& d : set.actions) {
            if (d.section != (int)sec || !d.key || !*d.key) continue;
            std::string item = std::string(" ") + d.label + " = " + d.key + ",";
            if (line.size() + item.size() > 100) { printf("%s\n", line.c_str()); line = "     "; }
            line += item;
        }
        if (line.back() == ',') line.pop_back();
        printf("%s\n", line.c_str());
    }
    printf("    fixed: Esc pause menu, F9 widescreen on/off, F10 state dump (SAVE/dumps/), F11 fullscreen,\n"
           "    F12 picture. Pads: as the Controls page lists them; Start held = pause menu\n");
}

// the game's sets by name, as --game takes them
std::string set_names(const app::GameModule& game) {
    std::string v;
    for (const app::GameSet& g : game.sets()) v += (v.empty() ? "" : ", ") + g.set;
    return v;
}

#ifndef __ANDROID__
// Started from another folder (a front end's): work in the program's own when
// the games are there and not here. A made game is looked for, not just a
// data/ folder: a front end can have a "Data" of its own.
void go_to_own_folder(const app::GameModule& game) {
    const char* b = SDL_GetBasePath();   // ends in a separator
    if (!b) return;
    const std::string base = b;
    auto made_in = [&](const std::string& dir) {
        for (const app::GameSet& g : game.sets()) if (m3::roms::made(dir + "data", g.set)) return true;
        return false;
    };
    auto is_dir = [](const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR; };
    if (made_in("")) return;
    if (!made_in(base) && (is_dir("roms") || !is_dir(base + "roms"))) return;   // (nothing made yet: the package's roms/)
    if (chdir(base.c_str()) != 0) fprintf(stderr, "could not work in %s\n", b);
}
#endif

void usage(const app::GameModule& game, const ui::ActionSet* own) {
    if (own) {
        printf("%s [--game SET] [--no-menu] [--data DIR] [--save DIR] [--size WxH] [--fullscreen] [--4:3] [--frames N]\n"
               "   [--press SCRIPT] [--press-menu SCRIPT] [--shot-at F,F..] [--shot-dir DIR] [--unthrottled] [--controllers]\n"
               "   [--mame-tint]  (textures take their polygon's colour by MAME's rule, not Supermodel's: every textured polygon)\n"
               "   (--game: that game for this run (%s); --no-menu: straight into it, Esc quits;\n"
               "    --size: a window of that size; tests: --frames, --press and --shot-at start the game\n"
               "    without the menu, inputs as %s, frames as fast as they run;\n"
               "    --controllers: list the pads and joysticks connected)\n",
               game.program_text().program.c_str(), set_names(game).c_str(), game.program_text().headless.c_str());
        usage_own_keys(*own);
        printf("%s", game.usage().c_str());
        return;
    }
    printf("%s [--game SET] [--no-menu] [--data DIR] [--save DIR] [--size WxH] [--fullscreen] [--4:3] [--frames N]\n"
           "   [--press SCRIPT] [--press-menu SCRIPT] [--shot-at F,F..] [--shot-dir DIR] [--unthrottled] [--controllers]\n"
           "   [--mame-tint]  (textures take their polygon's colour by MAME's rule, not Supermodel's: every textured polygon)\n"
           "   (--game: that game for this run (%s); --no-menu: straight into it, Esc quits;\n"
           "    --size: a window of that size; tests: --frames, --press and --shot-at start the game\n"
           "    without the menu, inputs as %s, frames as fast as they run;\n"
           "    --controllers: list the pads and wheels connected)\n"
           "  keys (change them in the menu's Controls, kept in SAVE/settings.ini): Left/Right steer,\n"
           "        Up accelerate, Down brake, A / Z shift up / down (4-speed lever), V change view\n"
           "        (F5-F8 views 1-4), 1 start, 5 coin, F2 test, F3 service; fixed: Esc pause menu,\n"
           "        F9 widescreen on/off, F10 state dump (SAVE/dumps/), F11 fullscreen, F12 picture. Pads: left stick, triggers,\n"
           "        shoulders shift, Y view, X special (START in a race), Back coin, both sticks pressed in\n"
           "        held 1 s state dump, Start tapped =\n"
           "        START, held = pause menu (in a race: at once)\n%s", game.program_text().program.c_str(), set_names(game).c_str(), game.program_text().headless.c_str(), game.usage().c_str());
}

// the pad's Start: a tap is the cabinet's START, held this long the pause menu
constexpr double START_HOLD_S = 0.5;
// both of a pad's sticks pressed in (L3 and R3) held this long: the state dump (F10's)
constexpr double DUMP_HOLD_S = 1.0;

} // namespace

namespace app {

int run(GameModule& module, int argc, char** argv) {
    plat::attach_parent_console();   // Windows: print into the command prompt it was started from
    plat::app_name() = module.name();   // the Vulkan app's name, settings.ini's first line
    m3::roms::use_table(module.romsets());   // the game's sets (the import, the boards' romset.json)
    module.register_looks();         // the sets' logo, font and title picture frames (arcade_look.h)
    if (const ui::ActionSet* a = module.actions()) ui::set_actions(*a);   // its own cabinet's actions (before any Settings)
#ifdef __ANDROID__
    // the app (docs/ANDROID.md phase 3): everything in its own files folder
    // (Android/data/<app id>/files: roms/, data/, save/, cache/), which adb can
    // reach; what the program prints goes to log.txt there
    if (const char* home = SDL_GetAndroidExternalStoragePath()) {
        if (chdir(home) != 0) return 1;
        for (const char* d : {"roms", "data", "save", "cache"}) plat::make_dir(d);
        if (freopen("log.txt", "w", stdout)) { setvbuf(stdout, nullptr, _IOLBF, 0); dup2(fileno(stdout), 2); }
    }
#endif
    std::string data = "data/" + module.sets().at(0).set, save = "save";   // (the game's first set until the settings name one)
    std::string game_arg;      // --game: that set for this run, from the usual data folder
    bool paths_given = false;  // --data, --save, --shot-dir: from the folder it was started in
    bool data_given = false;   // --data: that set for this run (the menu's Game not used)
    bool force_window = false, force_full = false, force_43 = false, no_menu = false;
    int win_w = 1280, win_h = 720;
    long long max_frames = -1;
    bool list_pads = false;
    bool unthrottled = false;   // tests: game frames as fast as they run (no sound pacing)
    std::vector<m3::Press> script;
    std::set<uint64_t> shot_at;
    std::string shot_dir;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--version") { printf("%s %s\n", module.name().c_str(), module.version().c_str()); return 0; }
        else if (a == "--data") { data = next(); data_given = paths_given = true; }
        else if (a == "--game") game_arg = next();
        else if (a == "--save") { save = next(); paths_given = true; }
        else if (a == "--size") { sscanf(next().c_str(), "%dx%d", &win_w, &win_h); force_window = true; }
        else if (a == "--fullscreen") force_full = true;
        else if (a == "--4:3") force_43 = true;
        else if (a == "--no-menu") no_menu = true;
        else if (a == "--frames") { max_frames = atoll(next().c_str()); no_menu = true; }
        else if (a == "--env") {   // NAME=VALUE: a debug switch (M3_*) where the environment can't be set (the Android app's launch)
            const std::string kv = next();
            const size_t eq = kv.find('=');
            if (eq != std::string::npos) { plat::set_env(kv.substr(0, eq).c_str(), kv.substr(eq + 1)); printf("env: %s\n", kv.c_str()); }
        }
        else if (a == "--unthrottled") unthrottled = true;
        else if (a == "--press-menu") { auto more = m3::parse_presses(next()); script.insert(script.end(), more.begin(), more.end()); }   // tests: with the menus
        else if (a == "--press") { auto more = m3::parse_presses(next()); script.insert(script.end(), more.begin(), more.end()); no_menu = true; }
        else if (a == "--shot-at") { std::string v = next(); for (char* p = v.data(); *p;) { shot_at.insert(strtoull(p, &p, 0)); if (*p == ',') p++; } }
        else if (a == "--shot-dir") { shot_dir = next(); paths_given = true; }
        else if (a == "--controllers") list_pads = true;
        else if (a == "--mame-tint") m3::scene_tint_all = false;   // textures tinted by MAME's rule, not Supermodel's (TECHNICAL.md 5 "Decals")
        else if (a == "--help" || a == "-h") { usage(module, module.actions()); return 0; }
        else if (module.arg(a, next)) {}   // the game's own
        else { fprintf(stderr, "unknown option %s\n", a.c_str()); usage(module, module.actions()); return 2; }
    }
    plat::pin_thread(plat::parse_cpus(getenv("M3_MAIN_CPU")));   // the window's thread: menus, pictures (a test switch)

    if (list_pads) {
        if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
        ui::list_controllers();
        SDL_Quit();
        return 0;
    }
    if (!game_arg.empty()) {
        bool known = false;
        for (const GameSet& g : module.sets()) known = known || g.set == game_arg;
        if (!known) { fprintf(stderr, "--game %s: not one of %s\n", game_arg.c_str(), set_names(module).c_str()); return 2; }
        if (data_given) { fprintf(stderr, "--game or --data, not both\n"); return 2; }
    }
#ifndef __ANDROID__
    if (!paths_given) go_to_own_folder(module);
#endif
    plat::make_dir(save);
    // the player's settings; options on the command line are for this run only
    ui::Settings settings;
    const std::string settings_path = save + "/settings.ini";
    ui::GameLines* opts = module.lines();   // the game's own lines in settings.ini
    if (module.bloom_by_default()) settings.bloom_by_default();
    settings.load(settings_path, opts);
    if (!module.program_text().engine_help.empty()) settings.first_engine_volume(module.program_text().engine_half);
    if (!module.program_text().voice_help.empty()) settings.first_voice_volume();
    if (settings.game_set.empty()) settings.game_set = module.sets().at(0).set;   // none saved: the game's first
    // the games whose ROMs are made (data/<set>/), the one played from the
    // settings (the main menu's Game) unless --data names one
    const std::string data_root = [&] { size_t sl = data.rfind('/'); return sl == std::string::npos ? std::string(".") : data.substr(0, sl); }();
    auto have_set = [&](const std::string& set) { return m3::roms::made(data_root, set); };
    std::vector<std::pair<std::string, std::string>> games;
    auto games_made = [&]() {   // the main menu's Game row: the game's sets made
        games.clear();
        for (const GameSet& g : module.sets())
            if (have_set(g.set)) games.push_back({g.set, g.title});
    };
    games_made();
    if (!game_arg.empty()) {
        if (have_set(game_arg)) { data = data_root + "/" + game_arg; data_given = true; }
        else {   // its zips are asked for in the menus, --no-menu or not (tests' runs end below instead)
            printf("--game %s: not made yet, the menus first\n", game_arg.c_str());
            if (max_frames < 0 && script.empty()) no_menu = false;
            else { fprintf(stderr, "no %s made in %s/\n", game_arg.c_str(), data_root.c_str()); return 1; }
        }
    }
    if (!data_given && have_set(settings.game_set)) data = data_root + "/" + settings.game_set;
    std::string err;
    // no game made yet: the ROMs screen first (the zips into data/, TECHNICAL 16)
    const bool need_roms = !data_given && games.empty();
    if (need_roms && no_menu) { { const ui::ProgramText pt = module.program_text(); fprintf(stderr, "no game made in %s/: give the zips (%s with the menu, or %s --import)\n", data_root.c_str(), pt.program.c_str(), pt.headless.c_str()); } return 1; }
    const ui::Settings stored = settings;
    if (force_window) settings.fullscreen = false;
    if (force_full) settings.fullscreen = true;
    if (force_43) settings.widescreen = false;
    bool keep_fullscreen = force_window || force_full, keep_widescreen = force_43;
    auto save_settings = [&]() {
        ui::Settings out = settings;
        if (keep_fullscreen) out.fullscreen = stored.fullscreen;
        if (keep_widescreen) out.widescreen = stored.widescreen;
        out.save(settings_path, opts);
    };
    save_settings();   // so the file lists every setting and binding

    app::Window window;   // SDL, the window, the renderer and its surface (core/app/window.h)
    auto window_title = [&](const std::string& set) { return module.window_title(set); };
    if (!window.open(window_title(data.substr(data.rfind('/') + 1)), win_w, win_h, settings.fullscreen, settings.gpu_driver, save_settings)) return 1;
    SDL_Window* win = window.win;
    m3::VkRenderer& gpu = window.gpu;
    gpu.set_layout(module.wide_layout());   // the game's widescreen layout (Cab603's: the race HUD and the selects)
    auto& in_background = app::Window::in_background;   // the app away (Android; window.h)
    auto& away_hold = app::Window::away_hold;
    auto& came_back = app::Window::came_back;
#ifdef __ANDROID__
    const std::string& drivers_root = window.drivers_root;
    const std::string& driver_used = window.driver_used;
    const std::string& driver_note = window.driver_note;
#endif
    int pw = window.pw, ph = window.ph;
    // the picture's size: the window's, or fewer lines scaled up (render_height)
    // in a race; a menu (or the pause) the window's own, so the menus are drawn
    // sharp at the screen's pixels (Android's 720 lines: the game font stretched
    // 1.5x was uneven). The menus are laid out at the window's size always
    // (UiFrame::width: placed right on a smaller picture too)
    static const bool hdr_test = getenv("M3_HDR") && atoi(getenv("M3_HDR"));   // debug: on a plain screen too
    auto screen_hdr = [&] { return hdr_test || window.screen_hdr(); };
    int ow = pw, oh = ph;
    bool out_menu = true;   // the output at the window's size for a menu
    std::atomic<bool> blurred{false};   // motion blur is on (Scene::blurred): set here, read where the board's scenes are walked
    auto set_output = [&](int w, int h) {
        m3::RenderSettings rs;
        ow = w; oh = h;
        if (settings.render_height > 0 && settings.render_height < h && !out_menu) {
            oh = settings.render_height;
            ow = int(int64_t(w) * oh / h);
        }
        rs.width = std::max(ow, 64); rs.height = std::max(oh, 48);
        rs.widescreen = settings.widescreen;
        rs.max_aspect = ui::Settings::aspect_of(settings.max_aspect);
        rs.lighting = settings.lighting;
        module.render_flags();
        rs.texture_filter = settings.texture_filter;
        rs.msaa = settings.msaa;
        rs.bloom = settings.bloom;
        rs.ao = settings.ao;
        rs.motion_blur = settings.motion_blur;
        blurred = settings.motion_blur > 0;
        rs.hdr = settings.hdr && screen_hdr(); rs.hdr_white = settings.hdr_white;
        rs.crt = settings.crt; rs.crt_count = settings.crt_lines; rs.crt_gaps = settings.crt_gaps; rs.crt_curve = settings.crt_curve;
        rs.scale_3d = float(settings.scale_3d) / 100.0f;
        rs.game_layout = true;   // the game's WideLayout (set at init)
        gpu.set_output(rs);
    };
    set_output(pw, ph);

    // the front end: its fonts, and the game's logo (made from the title
    // screen the first time the board shows it, then kept in the data folder)
    ui::Canvas canvas;
    if (!canvas.init(err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::string logo_path;
    bool have_logo = false;
    std::unique_ptr<m3::Scene> title_scene;          // the title picture's scene (title_picture.h), when made
    std::string title_set;                           // its game (ui::draw_title_picture's crop and look)
    std::vector<uint16_t> title_sheet0, title_sheet1;
    int title_drawn_w = 0, title_drawn_h = 0;         // the size it was drawn at
    bool title_sheets_used = false;                   // drawn: the game's sheets to be sent again
    auto load_logo = [&](const std::string& set) {
        logo_path = data_root + "/" + set + "/logo.png";
        std::vector<uint32_t> px;
        int lw = 0, lh = 0;
        have_logo = ui::load_png(logo_path, px, lw, lh);
        if (have_logo) canvas.set_logo(px, lw, lh);
        else canvas.set_logo({}, 0, 0);   // the name in type
        // the menus' arcade look: the game's font and the title picture (made
        // with the logo, ui::Preparer; drawn at the window's size by title_refresh)
        ui::GameFont font;
        if (ui::load_game_font(data_root + "/" + set, set, font)) canvas.set_game_font(std::move(font));
        else canvas.set_game_font({});
        // the title picture: kept when it is this game's already (a logo
        // finished later must not drop it: drawing it again takes ~0.8 s on a phone)
        if (set == title_set && title_scene) return;
        title_scene.reset();
        title_drawn_w = title_drawn_h = 0;
        canvas.set_title({}, 0, 0);
        auto ts = std::make_unique<m3::Scene>();
        title_set = set;
        if (ui::load_title_scene(ui::title_scene_path(data_root + "/" + set), *ts, title_sheet0, title_sheet1)) title_scene = std::move(ts);
        else { title_sheet0 = {}; title_sheet1 = {}; }
    };
    auto layout = [&]() {
        if (canvas.layout(pw, ph)) gpu.set_ui_atlas(canvas.atlas().data(), canvas.atlas_w(), canvas.atlas_h());
        std::vector<uint32_t> px;
        int w = 0, h = 0, layers = 0;
        if (canvas.take_title(px, w, h, layers)) gpu.set_ui_title(std::move(px), w, h, layers);
    };
    // the title picture drawn again for the window's size (the menus only:
    // ~60-150 ms on an HD 620); the game's sheets go again with its next frame
    auto title_refresh = [&]() {
        if (!title_scene || (title_drawn_w == pw && title_drawn_h == ph)) return;   // (the menus' size: the window's)
        title_drawn_w = pw; title_drawn_h = ph;
        std::vector<uint32_t> px;
        ui::TitleLight light;
        int layers = 1;
        const auto t0 = std::chrono::steady_clock::now();
        if (!ui::draw_title_picture(gpu, *title_scene, title_sheet0, title_sheet1, pw, ph, title_set, px, light, layers)) return;
        title_sheets_used = true;
        canvas.set_title(std::move(px), pw, ph, std::move(light), ui::arcade_look(title_set).title_water, layers);
        layout();
        printf("title picture: %dx%d in %.0f ms\n", pw, ph, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    };
    layout();
    ui::FrontEnd fe;
    fe.init(&settings, module.rows(), module.program_text());   // the game's rows in the menus
#ifdef __ANDROID__
    // Settings > Display's GPU driver rows: Adreno and Mali (both through libadrenotools)
    std::mutex driver_mu;
    std::string driver_chosen;                 // the file dialog's answer (another thread)
    auto drivers_view = [&]() {
        fe.drivers.drivers.clear();
        for (auto& d : plat::gpu_driver::list(drivers_root)) fe.drivers.drivers.push_back({d.dir, d.short_name()});
    };
    fe.drivers.shown = plat::gpu_driver::supported(gpu.vendor_id);
    fe.drivers.in_use = gpu.device_name + ", " + gpu.driver_info;
    fe.drivers.status = driver_note;
    drivers_view();
    auto driver_choose = [&]() {
        static const SDL_DialogFileFilter zips[] = {{"Zip files", "zip"}};
        static std::pair<std::mutex*, std::string*> ctx;
        ctx = {&driver_mu, &driver_chosen};
        SDL_ShowOpenFileDialog([](void* u, const char* const* files, int) {
            if (!files || !*files) return;
            auto* c = static_cast<std::pair<std::mutex*, std::string*>*>(u);
            std::lock_guard<std::mutex> l(*c->first);
            *c->second = *files;
        }, &ctx, win, zips, 1, nullptr, false);
    };
    // a zip chosen: unpacked into drivers/ (a few MB, read through SDL for content://)
    auto driver_install = [&]() {
        std::string path;
        {
            std::lock_guard<std::mutex> l(driver_mu);
            path.swap(driver_chosen);
        }
        if (path.empty()) return;
        size_t n = 0;
        void* bytes = SDL_LoadFile(path.c_str(), &n);
        plat::gpu_driver::Driver d;
        std::string e;
        if (!bytes) fe.drivers.status = std::string("Not installed: the zip could not be read (") + SDL_GetError() + ").";
        else if (!plat::gpu_driver::install(bytes, n, drivers_root, d, e)) fe.drivers.status = "Not installed: " + e + ".";
        else {
            fe.drivers.status = "Installed: " + d.label() + ". Choose it above, then start the app again.";
            printf("GPU driver: installed %s in %s/%s (library %s)\n", d.label().c_str(), drivers_root.c_str(), d.dir.c_str(), d.library.c_str());
        }
        SDL_free(bytes);
        drivers_view();
    };
#endif

    // ---- what is made from the ROMs after the import, in one go (TECHNICAL
    // 16, "One preparing step"): the logos and the game's jobs; the PREPARE
    // screen shows them (never freed: their threads may outlive run)
    ui::Preparer& prep = *new ui::Preparer(data_root);
    static m3::Model3 board;
    std::atomic<int> mode{no_menu ? GAME : MENU};
    std::atomic<bool> restart{false};   // the game thread: save, then power the board on again
    std::string cur_set;                // the game shown (this thread's copy; the game thread loads another)
    SDL_AudioStream* audio = nullptr;
    // what the game's hooks are lent (game_module.h): the functions filled in below, where they are made
    Shell shell{fe, canvas, settings, prep, board, mode, restart, data_root, save, cur_set};
    shell.have_set = have_set;
    shell.save_dir = [&](const std::string& set) { std::string d = save + "/" + set; plat::make_dir(d); return d; };
    shell.save_settings = save_settings;
    const Uint64 freq = SDL_GetPerformanceFrequency(), t0 = SDL_GetPerformanceCounter();
    auto clock_s = [&]() { return double(SDL_GetPerformanceCounter() - t0) / double(freq); };
    shell.clock = clock_s;
    shell.layout = [&]() { layout(); };
    module.prepare(shell);
    // jobs for every game made (the game's tagged ones when it wants them)
    auto prep_add = [&]() {
        std::vector<std::string> sets;
        for (const std::string& set : module.prepare_sets())
            if (have_set(set)) sets.push_back(set);
        prep.first = have_set(settings.game_set) ? settings.game_set : sets.empty() ? std::string() : sets[0];   // its logo run first
        prep.add(sets, module.prepare_tags());
    };
    shell.prep_add = prep_add;
    // the screen's rows (every frame); the menu's line while they go on behind it
    double prep_looked = -1;
    bool prep_left = false;   // the player went on from the first start's PREPARE: not shown again at the board's start
    auto prep_view = [&](double now) {
        ui::PrepareView& v = fe.prep;
        v.rows.clear();
        for (auto& r : prep.rows()) v.rows.push_back({r.name, r.state, r.done});
        v.progress = prep.progress();
        v.logos_making = prep.logos_making();
        v.menus_progress = prep.pieces_progress(fe.game);
        int done = 0;
        for (auto& r : v.rows) done += r.done;
        v.done = done == int(v.rows.size());
        fe.background_note = v.done ? std::string() : "Preparing in the background: " + std::to_string(done) + " of " + std::to_string(v.rows.size()) + " made";
        if (now - prep_looked >= 1.0) {   // files looked at: once a second
            prep_looked = now;
            module.prep_looked();
        }
    };
    shell.prep_view = prep_view;
    // a logo run to its title frame: Daytona 2's captured on this renderer,
    // written to data/<set>/logo.png; its set, or empty when none came
    auto take_logo = [&]() -> std::string {
        auto lm = prep.take_logo();
        if (!lm) return {};
        std::vector<uint32_t> px = std::move(lm->src.rgba);
        int lw = lm->src.w, lh = lm->src.h;
        bool ok = !px.empty();
        if (lm->src.scene) {
            ok = ui::capture_logo(gpu, [&](m3::VkRenderer& g) {
                g.draw(lm->src.scene.get(), lm->src.sheet0.data(), lm->src.sheet1.data(), true, nullptr);
            }, px, lw, lh);
        }
        const std::string path = data_root + "/" + lm->set + "/logo.png";
        const bool wrote = ok && write_png(path.c_str(), px.data(), lw, lh, true);
        if (wrote) { ui::mark_logo(data_root + "/" + lm->set, lm->set); printf("logo: %s (%dx%d)\n", path.c_str(), lw, lh); }
        else if (!ok) fprintf(stderr, "logo: not found on %s's title screen\n", lm->set.c_str());
        prep.logo_written(lm->set, wrote);
        return lm->set;
    };

    // ---- the ROMs screen (TECHNICAL 16): an import on its own thread from
    // roms/ and the zips chosen in a file dialog or dropped on the window (core/app/roms_screen.h)
    app::RomsImport roms(fe, data_root, {
        [&](const std::string& set) { return module.roms_title(set); },
        [&](const std::string& set) { return module.roms_hint(set); }});
    auto roms_start = [&]() { roms.start(); };
    auto roms_choose = [&]() { roms.choose(win); };
    auto roms_update = [&]() { return roms.update(); };
    bool roms_open = false;                    // the main loop: the ROMs screen shown last frame
    if (need_roms) {
        // a small loop of its own: no board yet
        roms_start();
        fe.show_roms(true);
        std::vector<SDL_Event> later;   // controllers found meanwhile: handed to the main loop
        std::vector<SDL_Gamepad*> pads;
        bool quit = false, preparing = false, prepared = false;
        int stick_y = 0;   // the left stick's last step (-1 up, 1 down, 0 back in the middle)
        const Uint64 c0 = SDL_GetPerformanceCounter(), cf = SDL_GetPerformanceFrequency();
        double last = 0;
        while (!quit) {
            double now = double(SDL_GetPerformanceCounter() - c0) / double(cf);
            float dt = float(now - last);
            last = now;
            ui::Input in;
            float density = SDL_GetWindowPixelDensity(win);   // pointer positions in the menus' pixels (the window's)
            // tests: M3_ROMS_DROP="T:PATH|PATH" drops those files on this screen at T seconds
            static const char* roms_drop = getenv("M3_ROMS_DROP");
            if (roms_drop && now >= atof(roms_drop)) {
                const char* c = strchr(roms_drop, ':');
                std::string list = c ? c + 1 : "";
                for (size_t p = 0; p < list.size();) {
                    size_t q = list.find('|', p); if (q == std::string::npos) q = list.size();
                    roms.drop(list.substr(p, q - p));
                    p = q + 1;
                }
                roms_drop = nullptr;
            }
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if ((e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) && e.key.key == SDLK_AC_BACK) e.key.key = SDLK_ESCAPE;   // Android's back
                switch (e.type) {
                case SDL_EVENT_QUIT: quit = true; break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    pw = e.window.data1; ph = e.window.data2;
                    gpu.resize_swapchain(pw, ph);
                    set_output(pw, ph);
                    layout();
                    break;
                case SDL_EVENT_DROP_FILE:
                    if (e.drop.data) roms.drop(e.drop.data);
                    break;
                case SDL_EVENT_JOYSTICK_ADDED: later.push_back(e); break;
                case SDL_EVENT_GAMEPAD_ADDED:
                    later.push_back(e);
                    if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) pads.push_back(g);
                    break;
                case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                    in.pad = true;
                    switch (e.gbutton.button) {
                    case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: in.nav.push_back(ui::Nav::Accept); break;
                    case SDL_GAMEPAD_BUTTON_EAST: in.nav.push_back(ui::Nav::Back); break;
                    case SDL_GAMEPAD_BUTTON_DPAD_UP: in.nav.push_back(ui::Nav::Up); break;
                    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: in.nav.push_back(ui::Nav::Down); break;
                    default: break;
                    }
                    break;
                case SDL_EVENT_GAMEPAD_AXIS_MOTION:   // the left stick up / down: a step each time it is pushed out
                    if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
                        int dir = e.gaxis.value < -18000 ? -1 : e.gaxis.value > 18000 ? 1 : 0;
                        if (dir && dir != stick_y) { in.pad = true; in.nav.push_back(dir < 0 ? ui::Nav::Up : ui::Nav::Down); }
                        if (dir || std::abs(int(e.gaxis.value)) < 9000) stick_y = dir;
                    }
                    break;
                case SDL_EVENT_MOUSE_MOTION:
                    in.mouse_moved = true; in.mouse_x = e.motion.x * density; in.mouse_y = e.motion.y * density;
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    if (e.button.button == SDL_BUTTON_LEFT) { in.mouse_click = true; in.mouse_x = e.button.x * density; in.mouse_y = e.button.y * density; }
                    break;
                case SDL_EVENT_KEY_DOWN:
                    if (e.key.key == SDLK_F11 && !e.key.repeat) { settings.fullscreen = !settings.fullscreen; keep_fullscreen = false; SDL_SetWindowFullscreen(win, settings.fullscreen); save_settings(); break; }
                    switch (e.key.key) {
                    case SDLK_UP: case SDLK_W: in.nav.push_back(ui::Nav::Up); break;
                    case SDLK_DOWN: case SDLK_S: in.nav.push_back(ui::Nav::Down); break;
                    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: if (!e.key.repeat) in.nav.push_back(ui::Nav::Accept); break;
                    case SDLK_ESCAPE: if (!e.key.repeat) in.nav.push_back(ui::Nav::Back); break;
                    default: break;
                    }
                    break;
                default: break;
                }
            }
            if (quit) break;
            const bool made = roms_update();
            // the ROMs screen stays until the starting game's font is made
            // (its logo run, ~frame 2000), then PREPARE in that font
            if (preparing && fe.on_roms()) {
                const auto& mk = fe.prep.logos_making;
                if (canvas.game_font_ok() || std::find(mk.begin(), mk.end(), fe.game) == mk.end()) fe.show_prepare(true);
                else { fe.roms.making = prep.title(fe.game); fe.roms.making_progress = fe.prep.menus_progress; fe.roms.status.clear(); }
            }
            fe.hdr_offered = gpu.hdr_rows() && screen_hdr();
            switch (fe.update(dt, in)) {
            case ui::Request::RomsChoose: roms_choose(); break;
            case ui::Request::RomsLook: roms_start(); break;
            case ui::Request::Quit: quit = true; break;
            case ui::Request::PrepareLeft: prepared = prep_left = true; break;
            default: break;
            }
            if (preparing) {
                prep_view(now);
                // the game to start made its logo: its font and title picture
                // at once (the PREPARE screen leaves Outfit for the game's font)
                // (the font and title picture come first, ~frame 2000 of its run: the loading screen ends)
                std::string lg = prep.take_pieces();
                const bool made_logo = lg.empty() && !(lg = take_logo()).empty();
                if (!lg.empty() && lg == (have_set(settings.game_set) ? settings.game_set : games[0].first)) {
                    load_logo(lg);
                    if (made_logo && have_logo) ui::play_pop(std::min(float(settings.volume) / 100.0f, 1.0f));   // the new logo appears: pop
                    layout();
                    gpu.set_ui_atlas(canvas.atlas().data(), canvas.atlas_w(), canvas.atlas_h());
                }
            }
            if (getenv("M3_UI_SHOTS_ROMS") && now >= atof(getenv("M3_UI_SHOTS_ROMS")) && !shot_dir.empty()) {   // tests: a picture of this screen
                static bool once = false;
                if (!once) {
                    once = true;
                    std::vector<uint32_t> px;
                    gpu.read_back(px);
                    plat::make_dir(shot_dir);
                    std::string path = shot_dir + "/roms.png";
                    if (write_png(path.c_str(), px.data(), gpu.output().width, gpu.output().height)) printf("picture: %s\n", path.c_str());
                }
            }
            canvas.begin(float(now));
            fe.draw(canvas, float(now), false);
            gpu.draw(nullptr, nullptr, &canvas.frame());
            gpu.present();
            if (made && !preparing) games_made();
            if (made && !preparing && !games.empty()) {
                // a game made (the job has ended: every set in the zips is made):
                // what is made from it next, on the PREPARE screen, then on to it
                prep_add();
                preparing = true;
                fe.game = have_set(settings.game_set) ? settings.game_set : games[0].first;   // the loading screen waits for this game's font
                prep_view(now);
                if (fe.prep.done) break;
            }
            if (prepared) break;
            // tests: a picture of the PREPARE screen at T seconds
            static const char* shot_prep = getenv("M3_UI_SHOTS_PREPARE");   // T[,T...]: prepare.png, then prepare_T.png
            static int prep_shots = 0;
            if (shot_prep && *shot_prep && preparing && now >= atof(shot_prep) && !shot_dir.empty()) {
                const double at = atof(shot_prep);
                shot_prep = strchr(shot_prep, ',');
                if (shot_prep) shot_prep++;
                std::vector<uint32_t> px;
                gpu.read_back(px);
                plat::make_dir(shot_dir);
                char nm[48];
                if (prep_shots++) snprintf(nm, sizeof nm, "/prepare_%.0f.png", at);
                else snprintf(nm, sizeof nm, "/prepare.png");
                std::string path = shot_dir + nm;
                if (write_png(path.c_str(), px.data(), gpu.output().width, gpu.output().height)) printf("picture: %s\n", path.c_str());
            }
        }
        for (auto* g : pads) SDL_CloseGamepad(g);
        if (quit) { SDL_Quit(); return 0; }
        for (auto& e : later) SDL_PushEvent(&e);
        data = data_root + "/" + (have_set(settings.game_set) ? settings.game_set : games[0].first);
    }

    module.attach(board);   // the game's hooks on the board
    if (!board.load(data, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    module.save_moved(save);
    // each game's EEPROM and backup RAM in <save>/<set>/
    auto game_save = shell.save_dir;
    board.load_nvram(game_save(board.cfg.set));
    board.power_on();
    if (!getenv("M3_NO_JIT")) board.enable_recompiler();   // the game's code to native code (TECHNICAL.md 8)
    // a new EEPROM: the game's defaults, LINK ID SINGLE (TECHNICAL 16)
    if (!board.single_if_new(err)) fprintf(stderr, "%s\n", err.c_str());
    module.eeprom_in(board, true);
    cur_set = board.cfg.set;
    SDL_SetWindowTitle(win, window_title(cur_set).c_str());
    load_logo(cur_set);
    layout();   // set_logo wants a new atlas (its scale 0 until laid out: the menu drawn at scale 0 after the ROMs screen)
    fe.games = games;
    fe.game = cur_set;

    SDL_AudioSpec aspec{SDL_AUDIO_S16, 2, m3::SoundBoard::SAMPLE_RATE};
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &aspec, nullptr, nullptr);
    if (audio) SDL_ResumeAudioStreamDevice(audio);
    else fprintf(stderr, "no sound: %s\n", SDL_GetError());
    // debug: M3_AUDIO_WAV=FILE keeps everything sent to the sound device
    static const char* audio_wav = getenv("M3_AUDIO_WAV");
    std::vector<int16_t> audio_sent;
    // the volume: the stream's gain up to 100, above it the limiter's (docs/TECHNICAL.md 6 "Volume above 100")
    m3::Limiter limiter(m3::SoundBoard::SAMPLE_RATE);
    std::mutex limiter_mu;                     // put_audio and clear_audio: either thread
    std::atomic<float> louder{1.0f};
    auto put_audio = [&](std::vector<int16_t> v) {
        std::lock_guard<std::mutex> l(limiter_mu);
        limiter.run(v, louder.load());
        SDL_PutAudioStreamData(audio, v.data(), int(v.size() * sizeof(int16_t)));
        if (audio_wav) audio_sent.insert(audio_sent.end(), v.begin(), v.end());
    };
    auto clear_audio = [&]() {
        if (!audio) return;
        std::lock_guard<std::mutex> l(limiter_mu);
        limiter.reset();
        SDL_ClearAudioStream(audio);
    };
    auto apply_volume = [&]() {
        const float k = float(settings.volume) / 100.0f;
        louder = std::max(k, 1.0f);
        if (audio) SDL_SetAudioStreamGain(audio, std::min(k, 1.0f));
    };
    apply_volume();
    shell.has_audio = audio != nullptr;
    shell.put_audio = put_audio;
    shell.audio_queued = [&]() { return audio ? SDL_GetAudioStreamQueued(audio) : -1; };
    shell.clear_audio = clear_audio;

    // ---- two threads: the game (board frames at the arcade's pace, the 3D
    // scene built at each display list's end, the tile memories copied)
    // and this one (events, controls, menus, tile layers, the renderer).
    // Finished frames pass through a triple buffer; the texture sheets
    // through a copy under a lock when the game changes them. TECHNICAL.md 5a.
    struct Published {
        std::shared_ptr<const m3::Scene> scene;
        m3::TileMem tiles;
        std::unique_ptr<FrameExtra> extra;   // the game's (GameModule::publish)
        uint64_t frame = 0;
        double time = 0;   // when it was handed over (clock_s): motion smoothing
    };
    static Published slots[3];
    for (Published& p : slots) p.extra = module.new_extra();
    int slot_write = 0, slot_ready = 1, slot_use = 2;
    bool slot_new = false;
    std::mutex slot_mutex;
    std::vector<uint16_t> sheet0(2048 * 1024), sheet1(2048 * 1024);
    uint64_t sheet_version = 0, sheet_drawn = ~0ull;
    std::mutex sheet_mutex;
    m3::Inputs keyed;                 // the player's controls, for the game thread
    std::mutex input_mutex;
    m3::DriveBoard::Motor motor_now;  // the drive board's motor after the last frame (under input_mutex; ui/force.h)
    std::atomic<bool> running{true};
    std::atomic<bool> board_hold{false};   // the PREPARE screen shown: no frames run (the makers have the CPU)
    std::string switch_to;              // with restart: load this set first (under switch_mu)
    std::mutex switch_mu;
    std::atomic<bool> switched{false};  // the game thread loaded another set: this thread follows (logo, title)
    bool arcade_restart = false;        // the arcade's settings changed in the main menu: restart on leaving that screen
    std::atomic<bool> played{false};    // the board has been shown since it was powered on
    bool booting = true;                // the board's boot screens since its power on (run as fast as they go)
    std::atomic<uint64_t> frames_run{0};
    const double frame_s = 1.0 / m3::Model3::FRAME_HZ;
    double t_board = 0, t_scene = 0, t_publish = 0;   // game thread (seconds)
    double dropped_s = 0;                              // game time given up for being too slow
    uint64_t behind_frames = 0;                        // frames run more than a frame late
    double t_tiles = 0, t_gpu = 0;                     // this thread
    uint64_t presents = 0;
    double game_secs = 0;                              // seconds shown in GAME
    // the slow-play report (core/app/slow_log.h): a line on the console and in <save>/slow.log
    app::SlowLog slow_log(save + "/slow.log");
    auto slow_note = [&](const std::string& line) { slow_log.note(line); };
    // the state dump (F10; src/ui/state_dump.h): the picture thread keeps a
    // second-by-second history and writes its part at the key; the game
    // thread, told by dump_game, measures 5 s of play and writes game.txt
    ui::StateDump state_dump;
    std::mutex dump_mu;
    std::string dump_game_dir;               // the game thread's part goes here (under dump_mu)
    std::atomic<bool> dump_game{false};
    std::atomic<uint64_t> g_board_us{0}, g_scene_us{0}, g_late{0}, g_frame{0};   // the game thread's, for the history
    std::atomic<int> g_game_mode{-1}, g_course{-1}, g_special{-1};
    std::atomic<bool> g_making{false};
    auto slow_stamp = [] { return app::SlowLog::stamp(); };

    // the music and effects volumes (the master one is the stream's gain)
    auto apply_mix = [&]() {
        board.sfx_volume = float(settings.sfx_volume) / 100.0f;
        board.engine_volume = settings.engine_volume < 0 ? -1.0f : float(settings.engine_volume) / 100.0f;
        board.voice_volume = settings.voice_volume < 0 ? -1.0f : float(settings.voice_volume) / 50.0f;   // the middle: the game's gain
        board.dsb.volume = float(settings.music_volume) / 100.0f;
        board.dsbz.volume = board.dsb.volume;
    };
    apply_mix();
    module.board_ready();   // the game's own boards and threads (Cab603: the menus' music, the dome's loader)
    std::shared_ptr<const void> sheets_hold;   // keeps the owner of the renderer's sheet pages 2-3 alive
    const void* sheets_given = nullptr;        // their owner (GameModule::graft_sheets)

    // the scene thread (core/app/scene_worker.h; TECHNICAL 5a "The scene thread")
    app::SceneWorker scenes;
    const bool scene_inline = scenes.is_inline();
    uint64_t copy_bytes = 0;                       // the game thread's: Real3D bytes copied for the scene thread

    std::thread game([&]() {
        plat::name_thread("game");
        plat::pin_thread(plat::parse_cpus(getenv("M3_GAME_CPU")));   // read once (a test switch: TECHNICAL 17 "Full speed, stage 1")
        std::vector<std::shared_ptr<m3::Scene>> pool;
        std::shared_ptr<const m3::Scene> current = std::make_shared<m3::Scene>();
        auto free_scene = [&]() {
            for (auto& p : pool) if (p.use_count() == 1) return p;
            pool.push_back(std::make_shared<m3::Scene>());
            return pool.back();
        };
        double game_time = clock_s();
        int last_mode = mode;
        bool away_saved = false;   // the app away: the EEPROM saved once
        SheetCopy sheet_copy{sheet0, sheet1, sheet_version, sheet_mutex};
        GameNumbers gn;
        while (running) {
            int m = mode;
            if (restart) {
                scenes.drain();   // (its copies may hold the old VROM's address)
                if (module.before_restart(board)) board.save_nvram(game_save(board.cfg.set));   // (else a linked session ends: its EEPROM was the link's)
                std::string to;
                { std::lock_guard<std::mutex> l(switch_mu); to.swap(switch_to); }
                if (!to.empty() && to != board.cfg.set) {
                    // the menu's Game: another set on the same board (its own recompiler cache and saves)
                    std::string from = board.cfg.set, e;
                    double t = clock_s();
                    if (!board.load(data_root + "/" + to, e)) {
                        fprintf(stderr, "%s\n", e.c_str());
                        board.load(data_root + "/" + from, e);
                    }
                    if (board.jit) board.enable_recompiler();
                    module.set_loaded(board);
                    printf("game: %s (loaded in %.1f s)\n", board.cfg.set.c_str(), clock_s() - t);
                    switched = true;
                }
                board.load_nvram(game_save(board.cfg.set));
                {   // a game's first start: its defaults, LINK ID SINGLE (TECHNICAL 16)
                    std::string e;
                    if (!board.single_if_new(e)) fprintf(stderr, "%s\n", e.c_str());
                }
                module.eeprom_in(board, false);
                board.comm.link_lost = false;
                board.comm.link_frame = 0;
                module.link_start(board);   // (a linked session's: its EEPROM the link's, never saved)
                board.power_on();
                current = std::make_shared<m3::Scene>();
                played = false;
                booting = true;
                restart = false;
            }
            double now = clock_s();
            if (m != last_mode) { game_time = now - frame_s; last_mode = m; }
            module.music(m);
            const Link link = module.link();
            // the app away: no frames (linked, the race goes on: the others wait for us);
            // the EEPROM saved at once, as Android may end an app that is away without a word
            if ((in_background || away_hold) && link != Link::LINKED) {
                if (!away_saved) {
                    away_saved = true;
                    if (link == Link::NONE) board.save_nvram(game_save(board.cfg.set));
                    printf("app away: board held, EEPROM saved (frame %llu)\n", (unsigned long long)board.frame);
                    fflush(stdout);
                }
                SDL_Delay(5); game_time = clock_s() - frame_s; continue;
            }
            away_saved = false;
            if (m == PAUSED && link != Link::LINKED) { SDL_Delay(5); continue; }   // linked, the race goes on under the pause menu
            if (board_hold && link != Link::LINKED) { SDL_Delay(5); game_time = clock_s() - frame_s; continue; }
            // the game's screen over its board may hold it (Cab603: our course select, before Daytona's timer decides)
            if (module.hold(board)) { SDL_Delay(5); game_time = clock_s() - frame_s; continue; }
            // the boot's screens run as fast as they go, seen or behind the menu; not linked (lock-step)
            if (booting && module.booted(board)) booting = false;
            bool fast = unthrottled || (booting && link == Link::NONE) || module.fast(board);
            if (fast) game_time = now - frame_s;
            if (game_time + frame_s > now) { SDL_DelayPrecise(Uint64((game_time + frame_s - now) * 1e9)); continue; }
            if (now - game_time > 0.25) {   // too slow: drop time rather than spiral
                dropped_s += now - frame_s - game_time;
                if (getenv("M3_LOG_LATE")) fprintf(stderr, "frame %llu: %.2f s behind, dropped (at %.1f s)\n", (unsigned long long)board.frame, now - game_time, now);
                game_time = now - frame_s;
            }
            // how far behind the arcade's clock the board is (a frame or more: it is not keeping up)
            if (!fast && m == GAME && now - game_time > 2 * frame_s) behind_frames++;
            if (m == GAME) {
                played = true;
                std::lock_guard<std::mutex> l(input_mutex);
                board.inputs.in0 = keyed.in0;
                board.inputs.in2 = keyed.in2;
                for (int i = 0; i < 3; i++) board.inputs.analog[i] = keyed.analog[i];
            } else {
                board.inputs = m3::Inputs{};   // nobody at the cabinet
                if (ui::driving_actions()) board.inputs.in2 = uint8_t(~0x50);   // the lever where the player's is (gear 1)
            }
            if (!script.empty()) m3::apply_presses(board, script, [&](const std::string& n) { return module.press(board, n); });
            module.inputs(board);
            ram_poke(board);   // debug: M3_RAM_POKE
            double a = clock_s();
            board.run_frame();
            module.after_frame(board);   // (a game without a drive board program sets board.drive.motor here)
            {
                std::lock_guard<std::mutex> l(input_mutex);
                motor_now = board.drive.motor;
            }
            double b = clock_s();
            t_board += b - a;
            game_time += frame_s;
            if (board.frame_3d_ready) {
                auto sc = free_scene();
                sc->blurred = blurred;
                module.scene(board, *sc);
                copy_bytes += scenes.submit(std::move(sc), board.real3d, current);
                board.frame_3d_ready = false;
            }
            scenes.take(current);
            double c = clock_s();
            t_scene += c - b;
            {   // the slow-play report, game thread: frames more than two frames late over a 5 s stretch
                static double w_start = 0, w_board = 0, w_board_max = 0, w_scene = 0, w_snd_wait0 = 0, w_snd_work0 = 0;
                static uint64_t w_frames = 0, w_late = 0;
                if (m == GAME && !fast) {
                    if (!w_frames) w_start = c, w_snd_wait0 = board.snd_wait_s, w_snd_work0 = board.snd_work_s;
                    w_frames++; w_board += b - a; w_scene += c - b; w_board_max = std::max(w_board_max, b - a);
                    if (now - game_time > 2 * frame_s) w_late++;
                    if (c - w_start >= 5) {
                        if (w_late * 4 > w_frames && board.frame > 1200) {   // not the boot (its code first translated)
                            const std::string prep_now = prep.making();
                            char line[700];
                            snprintf(line, sizeof line, "%s slow game: %llu of %llu frames late in %.1f s; board %.1f ms a frame (max %.1f; waiting for the sound thread %.1f, its work %.1f), scene %.1f ms; "
                                     "frame %llu, %s, preparing %s",
                                     slow_stamp().c_str(), (unsigned long long)w_late, (unsigned long long)w_frames, c - w_start,
                                     w_board / w_frames * 1e3, w_board_max * 1e3, (board.snd_wait_s - w_snd_wait0) / w_frames * 1e3,
                                     (board.snd_work_s - w_snd_work0) / w_frames * 1e3, w_scene / w_frames * 1e3, (unsigned long long)board.frame,
                                     module.slow_status(board).c_str(), prep_now.empty() ? "nothing" : prep_now.c_str());
                            slow_note(line);
                        }
                        w_frames = w_late = 0; w_board = w_board_max = w_scene = 0;
                    }
                } else w_frames = w_late = 0, w_board = w_board_max = w_scene = 0;
            }
            {   // the history's numbers (state dump)
                g_frame = board.frame;
                g_board_us += uint64_t((b - a) * 1e6);
                g_scene_us += uint64_t((c - b) * 1e6);
                if (!fast && m == GAME && now - game_time > 2 * frame_s) g_late++;
                module.numbers(board, gn);
                g_game_mode = gn.game_mode;
                g_course = gn.course;
                g_special = gn.special;
                g_making = gn.making;
            }
            {   // the state dump's game part (F10): 5 s of play measured, then game.txt
                struct JitCounts { uint64_t ready = 0, asked = 0, dropped = 0, inval = 0, cached = 0; double compile = 0; };
                auto jit_counts = [&]() {
                    JitCounts j;
                    if (auto* r = board.jit.get()) j = {r->blocks_ready, r->blocks_asked, r->blocks_dropped, r->invalidations, r->from_cache, r->compile_seconds};
                    return j;
                };
                static std::string dir;
                static uint64_t from = 0, dma0 = 0, scsi0 = 0, unk0 = 0;
                static double wall0 = 0, board0 = 0, scene0 = 0, publish0 = 0, cpu0 = 0, build0 = 0;
                static uint64_t copy0 = 0, drop0 = 0;
                auto build_now = [&]() { return scenes.stats(); };
                static JitCounts j0;
                static std::vector<uint32_t> pcs;
                if (dump_game.exchange(false)) {
                    { std::lock_guard<std::mutex> l(dump_mu); dir = dump_game_dir; }
                    if (FILE* f = fopen((dir + "/ram.bin").c_str(), "wb")) { fwrite(board.ram.data(), 1, board.ram.size(), f); fclose(f); }
                    from = board.frame; wall0 = clock_s(); board0 = t_board; scene0 = t_scene; publish0 = t_publish;
                    std::tie(build0, drop0) = build_now(); copy0 = copy_bytes;
                    cpu0 = plat::process_cpu_s();
                    dma0 = board.dma_runs; scsi0 = board.scsi_runs; unk0 = board.unknown_reads + board.unknown_writes;
                    j0 = jit_counts();
                    pcs.clear(); pcs.reserve(300000);
                    board.prof = {}; board.profile = true; board.pc_samples = &pcs;
                }
                const double span = clock_s() - wall0;
                if (!dir.empty() && (board.frame >= from + 288 || board.frame < from || span > 30)) {
                    board.profile = false; board.pc_samples = nullptr;
                    const uint64_t frames = board.frame >= from ? board.frame - from : 0;
                    const double nf = double(std::max<uint64_t>(frames, 1));
                    const auto& p = board.prof;
                    const double pn = double(std::max<uint64_t>(p.frames, 1));
                    const JitCounts j1 = jit_counts();
                    if (FILE* f = fopen((dir + "/game.txt").c_str(), "w")) {
                        fprintf(f, "the game thread over %llu frames from %llu, %.2f s of wall time (%s); %.1f frames a second (the arcade's %.2f)\n"
                                   "process CPU %.0f%% (100 = one core)\n\n",
                                (unsigned long long)frames, (unsigned long long)from, span, ui::StateDump::stamp().c_str(), double(frames) / span,
                                m3::Model3::FRAME_HZ, (plat::process_cpu_s() - cpu0) / span * 100);
                        fprintf(f, "ms a frame: board %.2f (main CPU %.2f, sound board %.2f, music boards %.2f, SB special's sound board %.2f), "
                                   "3D scene %.2f, hand-over %.2f; the arcade's frame %.2f\n",
                                (t_board - board0) / nf * 1e3, p.cpu / pn * 1e3, p.sound / pn * 1e3, p.music / pn * 1e3, p.extra / pn * 1e3,
                                (t_scene - scene0) / nf * 1e3, (t_publish - publish0) / nf * 1e3, frame_s * 1e3);
                        if (scene_inline) fprintf(f, "the 3D scene built on the game thread (M3_SCENE_INLINE)\n");
                        else {
                            const auto [b1, d1] = build_now();
                            fprintf(f, "the scene thread: building %.2f ms a frame, %llu scenes replaced before they were built; "
                                       "the game thread's 3D scene time holds the copies: %.0f KB a frame\n",
                                    (b1 - build0) / nf * 1e3, (unsigned long long)(d1 - drop0), double(copy_bytes - copy0) / nf / 1024.0);
                        }
                        fprintf(f, "state: set %s, window mode %d (0 menu 1 game 2 paused 3 the game's screen), %s, audio queued %d bytes\n",
                                board.cfg.set.c_str(), int(mode), module.dump_state(board).c_str(), audio ? SDL_GetAudioStreamQueued(audio) : -1);
                        {   const std::string prep_now = prep.making();   // PREPARE's jobs under way (beside the game: a dome maker takes a core)
                            fprintf(f, "preparing: %s\n", prep_now.empty() ? "nothing" : prep_now.c_str()); }
                        if (current)
                            fprintf(f, "the last 3D scene: %zu opaque and %zu see-through vertices, %zu viewports, %zu instances, %zu point lights\n",
                                    current->opaque.size(), current->alpha.size(), current->viewports.size(), current->instances.size(),
                                    current->point_lights.size());
                        module.dump(f, board, current.get());
                        fprintf(f, "board: DMA runs %llu, SCSI runs %llu, unknown accesses %llu (in the span)\n",
                                (unsigned long long)(board.dma_runs - dma0), (unsigned long long)(board.scsi_runs - scsi0),
                                (unsigned long long)(board.unknown_reads + board.unknown_writes - unk0));
                        fprintf(f, "recompiler: %s; blocks ready %llu (+%llu), asked %llu (+%llu), dropped %llu (+%llu), invalidations %llu (+%llu), "
                                   "from the cache %llu, compiling %.2f s (+%.2f)\n",
                                board.jit ? "on" : "off", (unsigned long long)j1.ready, (unsigned long long)(j1.ready - j0.ready),
                                (unsigned long long)j1.asked, (unsigned long long)(j1.asked - j0.asked),
                                (unsigned long long)j1.dropped, (unsigned long long)(j1.dropped - j0.dropped),
                                (unsigned long long)j1.inval, (unsigned long long)(j1.inval - j0.inval),
                                (unsigned long long)j1.cached, j1.compile, j1.compile - j0.compile);
                        std::map<uint32_t, uint64_t> hist;
                        for (uint32_t pc : pcs) hist[pc]++;
                        std::vector<std::pair<uint64_t, uint32_t>> top;
                        for (auto& [pc, n] : hist) top.push_back({n, pc});
                        std::sort(top.rbegin(), top.rend());
                        fprintf(f, "\nthe main CPU's places at the end of its run slices (%zu samples, %zu places), the busiest:\n", pcs.size(), hist.size());
                        for (size_t i = 0; i < top.size() && i < 40; i++)
                            fprintf(f, "  %08x %6.2f%%\n", top[i].second, 100.0 * double(top[i].first) / double(std::max<size_t>(pcs.size(), 1)));
                        fclose(f);
                    }
                    printf("state dump: the game's part written (%s/game.txt)\n", dir.c_str());
                    dir.clear();
                    pcs.clear(); pcs.shrink_to_fit();
                }
            }
            // the board's sound: the game's changes first (true: heard on its screen too)
            const bool heard_on_screen = module.audio(board, m);
            if ((m == GAME || (m == SCREEN && heard_on_screen)) && audio && !board.audio.empty() && !in_background && SDL_GetAudioStreamQueued(audio) < m3::SoundBoard::SAMPLE_RATE * 4 * 12 / 100)
                put_audio(board.audio);
            board.audio.clear();
            bool tex = false;
            for (auto d : board.real3d.tex_dirty) if (d) { tex = true; break; }
            if (tex) {
                std::lock_guard<std::mutex> l(sheet_mutex);
                memcpy(sheet0.data(), board.real3d.texture_ram[0].data(), sheet0.size() * 2);
                memcpy(sheet1.data(), board.real3d.texture_ram[1].data(), sheet1.size() * 2);
                sheet_version++;
                std::fill(board.real3d.tex_dirty.begin(), board.real3d.tex_dirty.end(), 0);
            }
            module.sheets(board, sheet_copy, tex);   // the game's changes to its copy (Cab603: a Scud course's map)
            if (m == GAME || m == SCREEN) {   // (the game's screen: its board under it)
                Published& w = slots[slot_write];
                w.scene = current;
                w.tiles.copy_from(board);
                module.publish(board, w.tiles, w.extra.get());
                w.frame = board.frame;
                w.time = clock_s();
                std::lock_guard<std::mutex> l(slot_mutex);
                std::swap(slot_write, slot_ready);
                slot_new = true;
            }
            t_publish += clock_s() - c;
            uint64_t n = ++frames_run;
            if (max_frames >= 0 && (long long)n >= max_frames) running = false;
        }
    });

    ui::Controls controls(settings);
    if (module.actions()) controls.cabinet = [&module](const ui::ActionState& st, m3::Inputs& in) { module.cabinet(st, in); };
    ui::Force force;                   // the drive board's motor out to wheels and pads (TECHNICAL 9c4)
    force.set(settings.force_strength, settings.pad_rumble, settings.force_reverse);
    std::vector<uint32_t> below, above;
    double last_t = 0;
    uint64_t last_shot_frame = 0;
    bool shot_now = false;
    std::string dump_pic_dir;          // the state dump's picture goes here (F10)
    double title_until = 0;            // the window's title says where the dump went until then
    std::string corner_note;           // a line in the top right corner until note_until (the dump's folder)
    double note_until = 0;
    auto dump_now = [&]() {   // F10: the state dump (src/ui/state_dump.h)
        const std::string dir = ui::StateDump::make_folder(save);
        if (dir.empty()) { printf("state dump: could not make a folder in %s/dumps\n", save.c_str()); return; }
        state_dump.write_history(dir);
        ui::StateDump::sample_threads(dir, 3.0);
        ui::StateDump::copy_file(save + "/settings.ini", dir + "/settings.ini");
        ui::StateDump::copy_file(save + "/slow.log", dir + "/slow.log");
        if (FILE* f = fopen((dir + "/info.txt").c_str(), "w")) {
            int ww = 0, wh = 0, pw2 = 0, ph2 = 0;
            SDL_GetWindowSize(win, &ww, &wh);
            SDL_GetWindowSizeInPixels(win, &pw2, &ph2);
            const auto& o = gpu.output();
            fprintf(f, "state dump %s; the program built %s %s\n", ui::StateDump::stamp().c_str(), __DATE__, __TIME__);
            fprintf(f, "set %s, window mode %d (0 menu 1 game 2 paused 3 courses), %.1f s since start, board frame %llu, %llu frames run, %llu pictures\n",
                    cur_set.c_str(), int(mode), clock_s(), (unsigned long long)g_frame.load(), (unsigned long long)frames_run.load(), (unsigned long long)presents);
            fprintf(f, "GPU %s; window %dx%d (%dx%d pixels), drawn %dx%d, the 3D %dx%d, msaa %d, bloom %d, ambient occlusion %d, HDR %d (offered %d, shown %d, white %d), widescreen %d, fullscreen %d, smoothing %d, unthrottled %d\n",
                    gpu.device_name.c_str(), ww, wh, pw2, ph2, o.width, o.height, gpu.width_3d(), gpu.height_3d(), o.msaa, int(o.bloom), o.ao, int(o.hdr), int(gpu.hdr_offered), int(gpu.hdr_now()), o.hdr_white, int(o.widescreen),
                    int(settings.fullscreen), int(settings.smooth), int(unthrottled));
            fprintf(f, "time so far: game thread board %.1f s, scene %.1f s; picture thread tile layers %.1f s, renderer %.1f s; dropped for running slow %.1f s, frames late %llu\n",
                    t_board, t_scene, t_tiles, t_gpu, dropped_s, (unsigned long long)behind_frames);
            fprintf(f, "files: history.csv (the last 10 minutes, a row a second), threads.txt (3 s from the key), picture.png, "
                       "game.txt and ram.bin (the game thread: 5 s of play from the key; not while paused), settings.ini, slow.log\n");
            fclose(f);
        }
        { std::lock_guard<std::mutex> l(dump_mu); dump_game_dir = dir; }
        dump_game = true;
        dump_pic_dir = dir;
        shot_now = true;
        slow_note(slow_stamp() + " state dump (F10): " + dir);
        SDL_SetWindowTitle(win, (window_title(cur_set) + " - state saved: " + dir).c_str());
        title_until = clock_s() + 8;
        corner_note = "State dump: " + dir;   // a phone has no window title (shown once the dump's picture is taken)
    };
    double sticks_down = -1;           // a pad's L3 and R3 both down since (the state dump at DUMP_HOLD_S)
    bool sticks_fired = false;
    double start_down = -1;            // the pad's Start: when it went down (in the game)
    bool start_passing = false;        // ... down on a select screen: the cabinet's START held while it is
    bool pad_start_held = false;       // the pad's Start is down (anywhere; our course select's mirror pick)
    std::map<SDL_JoystickID, std::array<float, SDL_GAMEPAD_AXIS_COUNT>> axis_prev;
    float stick_hold[4] = {0, 0, 0, 0};
    std::vector<SDL_Gamepad*> menu_pads;   // the front end's own handles (the controls keep theirs)
    // motion smoothing (TECHNICAL.md 5b): the last three different scenes and
    // when they arrived; pictures in between drawn at the display's rate
    std::shared_ptr<const m3::Scene> sm[3];   // oldest first; sm[2] the newest
    double sm_t[3] = {0, 0, 0};
    uint64_t sm_frame = 0;
    m3::Scene sm_out;
    uint64_t smooth_draws = 0;
    Uint64 fps_t = SDL_GetPerformanceCounter();
    uint64_t fps_frames = 0;
    float fps_shown = 0;

    auto enter_game = [&]() {
        clear_audio();
        mode = GAME;
        SDL_HideCursor();
    };
    auto open_pause = [&]() {
        mode = PAUSED;
        clear_audio();
        fe.show_pause();
        SDL_ShowCursor();
        start_down = -1;
        start_passing = false;
        controls.hold_start(false);
    };
    shell.enter_game = enter_game;
    // the game's own screen over its running board (Cab603: our course select)
    shell.show_screen = [&](ui::GameScreen* gs) {
        mode = SCREEN;
        clear_audio();
        fe.show_screen(gs);
        SDL_ShowCursor();
        start_down = -1;
        start_passing = false;
    };
    shell.to_menu = [&]() {
        mode = MENU;
        clear_audio();
        SDL_ShowCursor();
    };
    // the main menu's Game: the board starts the other game behind the menu
    auto change_game = [&]() {
        {
            std::lock_guard<std::mutex> l(switch_mu);
            switch_to = fe.game;
        }
        load_logo(fe.game);    // its logo at once (the menu names it already)
        layout();
        gpu.set_ui_atlas(canvas.atlas().data(), canvas.atlas_w(), canvas.atlas_h());
        restart = true;
    };
    shell.change_game = change_game;
    auto toggle_fullscreen = [&]() {
        settings.fullscreen = !settings.fullscreen;
        keep_fullscreen = false;
        SDL_SetWindowFullscreen(win, settings.fullscreen);
        save_settings();
    };
    if (mode == MENU) fe.show_title();
    // something not made yet (a game's first start after the import, a new
    // version of the packs, files deleted): the PREPARE screen first
    prep_add();
    prep_view(0);
    if (mode == MENU && !fe.prep.done && !prep_left) fe.show_prepare(false);
    else SDL_HideCursor();

    // debug: keys pushed and pictures taken at given seconds (M3_UI_SCRIPT, M3_UI_SHOTS: core/app/ui_script.h)
    app::UiScript ui_script;
    auto ui_shot = [&](double now) { ui_script.shoot(now, gpu, shot_dir.empty() ? save + "/shots" : shot_dir); };

    while (running) {
        double now = clock_s();
        float dt = float(now - last_t);
        last_t = now;
#ifdef __ANDROID__
        driver_install();   // a driver's zip chosen in Settings
        window.driver_drew(now);
#endif
        {   // the state dump's history: a row a second
            static double next = 1, cpu_prev = 0, tiles_prev = 0, gpu_prev = 0;
            static uint64_t frames_prev = 0, presents_prev = 0, board_prev = 0, scene_prev = 0, late_prev = 0;
            if (now >= next) {
                const double span = now - (next - 1);
                ui::StateDump::Second r;
                r.t = now;
                const uint64_t fr = frames_run, bu = g_board_us, su = g_scene_us, lt = g_late;
                const double cpu = plat::process_cpu_s();
                const double nf = double(std::max<uint64_t>(fr - frames_prev, 1)), np = double(std::max<uint64_t>(presents - presents_prev, 1));
                r.board_fps = double(fr - frames_prev) / span;
                r.pictures_fps = double(presents - presents_prev) / span;
                r.board_ms = double(bu - board_prev) / nf * 1e-3;
                r.scene_ms = double(su - scene_prev) / nf * 1e-3;
                r.tiles_ms = (t_tiles - tiles_prev) / np * 1e3;
                r.gpu_ms = (t_gpu - gpu_prev) / np * 1e3;
                r.cpu_pct = (cpu - cpu_prev) / span * 100;
                r.frame = g_frame;
                r.late = lt - late_prev;
                r.ui_mode = mode; r.game_mode = g_game_mode; r.course = g_course; r.special = g_special; r.making = g_making;
                const plat::MemUse m = plat::mem_use();
                r.rss_mb = double(m.rss) / (1 << 20);
                r.heap_mb = m.heap_used < 0 ? -1.0 : double(m.heap_used) / (1 << 20);
                state_dump.add(r);
                frames_prev = fr; presents_prev = presents; board_prev = bu; scene_prev = su; late_prev = lt;
                cpu_prev = cpu; tiles_prev = t_tiles; gpu_prev = t_gpu;
                next = now + 1;
            }
            if (title_until > 0 && now > title_until) { title_until = 0; SDL_SetWindowTitle(win, window_title(cur_set).c_str()); }
        }
        module.frame_start(now);   // the game's flow (Cab603: our course select over Daytona's)
        // the game's screen over its board (Cab603: our course select over
        // Daytona's own, the board running under it, the pick's pack being
        // made, the board held, and Daytona's "course decided" after the pick)
        const bool select_over = mode == SCREEN;
        const bool menu = mode != GAME;
        if (menu != out_menu) { out_menu = menu; set_output(pw, ph); }   // a menu: the window's own size (above)
        ui::Input in;
        float density = SDL_GetWindowPixelDensity(win);   // pointer positions in the menus' pixels (the window's)
        if (ui_script.push_due(now)) controls.script_keys = ui_script.held();   // the game's keys read the keyboard's state
        if (came_back.exchange(false)) {   // Android: back after the app was left (home, screen off, a call)
            if (mode == GAME && !no_menu) open_pause();   // the race waits in the pause menu
            clear_audio();       // no stale sound from before
            away_hold = false;                            // the game thread goes on
            printf("app back: the board goes on (frame %llu)\n", (unsigned long long)board.frame);
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if ((e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) && e.key.key == SDLK_AC_BACK) e.key.key = SDLK_ESCAPE;   // Android's back
            if (e.type == SDL_EVENT_JOYSTICK_REMOVED) force.removed(e.jdevice.which);   // before Controls closes it
            controls.event(e);
            switch (e.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                pw = e.window.data1; ph = e.window.data2;
                gpu.resize_swapchain(pw, ph);
                set_output(pw, ph);
                layout();
                break;
            case SDL_EVENT_WINDOW_HDR_STATE_CHANGED:   // the screen's HDR mode switched
                gpu.resize_swapchain(pw, ph);
                set_output(pw, ph);
                break;
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                settings.fullscreen = e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
                break;
            case SDL_EVENT_GAMEPAD_ADDED: if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) menu_pads.push_back(g); break;
            case SDL_EVENT_DROP_FILE:   // zips dropped on the window: the ROMs screen takes them
                if (e.drop.data && menu) {
                    roms.drop(e.drop.data);
                    if (!fe.on_roms() && mode == MENU) { fe.show_main(); fe.show_roms(false); }
                }
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                for (auto it = menu_pads.begin(); it != menu_pads.end(); ++it)
                    if (SDL_GetGamepadID(*it) == e.gdevice.which) { SDL_CloseGamepad(*it); menu_pads.erase(it); break; }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START) pad_start_held = true;
                if (menu) {
                    in.pad = true;
                    in.any_press = true;
                    if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START) in.cancel = true;
                    else if (const char* name = SDL_GetGamepadStringForButton(SDL_GamepadButton(e.gbutton.button))) in.pad_name = name;
                    switch (e.gbutton.button) {
                    // (the D-pad: held, with repeat, below)
                    case SDL_GAMEPAD_BUTTON_SOUTH: in.nav.push_back(ui::Nav::Accept); break;
                    case SDL_GAMEPAD_BUTTON_EAST: in.nav.push_back(ui::Nav::Back); break;
                    case SDL_GAMEPAD_BUTTON_START:   // (our course select: only held for the mirror, below)
                        if (!fe.on_game_screen()) in.nav.push_back(mode == PAUSED ? ui::Nav::Back : ui::Nav::Accept);
                        break;
                    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: in.nav.push_back(ui::Nav::PrevPage); break;
                    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: in.nav.push_back(ui::Nav::NextPage); break;
                    default: break;
                    }
                } else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START && module.pad_racing()) {
                    open_pause();   // in a race Start has nothing else to do (the specials are on X)
                } else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
                    start_down = now;
                    start_passing = module.pad_selecting();
                    if (start_passing) { controls.hold_start(true); controls.pulse_start(); }
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START) pad_start_held = false;
                // a tap of Start is the cabinet's START (held: the pause menu, below;
                // on a select screen, held as long as the button is)
                if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START && controls.start_held()) controls.hold_start(false);
                if (!menu && e.gbutton.button == SDL_GAMEPAD_BUTTON_START && start_down >= 0) {
                    if (!start_passing && now - start_down < START_HOLD_S) controls.pulse_start();
                    start_down = -1;
                    start_passing = false;
                }
                break;
            case SDL_EVENT_TEXT_INPUT:
                if (menu && e.text.text) in.text += e.text.text;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (menu) { in.mouse_moved = true; in.mouse_x = e.motion.x * density; in.mouse_y = e.motion.y * density; }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (menu && e.button.button == SDL_BUTTON_LEFT) {
                    in.mouse_click = true;
                    in.mouse_x = e.button.x * density; in.mouse_y = e.button.y * density;
                }
                break;
            case SDL_EVENT_KEY_DOWN: {
                SDL_Keycode k = e.key.key;
                // keys that work everywhere
                if (!e.key.repeat) {
                    if (k == SDLK_F11 || (k == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT))) { toggle_fullscreen(); break; }
                    if (k == SDLK_F12) { shot_now = true; break; }
                    if (k == SDLK_F10) { dump_now(); break; }
                    if (k == SDLK_F9) {
                        settings.widescreen = !settings.widescreen;
                        keep_widescreen = false;
                        set_output(pw, ph);
                        save_settings();
                        break;
                    }
                }
                if (!menu) {
                    if (k == SDLK_ESCAPE && !e.key.repeat) {
                        if (no_menu) running = false;   // no menu to go to: back to the front end
                        else open_pause();
                    }
                    break;
                }
                if (k == SDLK_BACKSPACE) in.backspace = true;
                if (!e.key.repeat) {
                    in.any_press = true;
                    if (k == SDLK_ESCAPE) in.cancel = true;
                    else if (k == SDLK_DELETE) in.clear = true;
                    else if (const char* name = SDL_GetKeyName(k); name && *name) in.key_name = name;
                }
                in.pad = false;
                switch (k) {
                case SDLK_UP: case SDLK_W: in.nav.push_back(ui::Nav::Up); break;
                case SDLK_DOWN: case SDLK_S: in.nav.push_back(ui::Nav::Down); break;
                case SDLK_LEFT: case SDLK_A: in.nav.push_back(ui::Nav::Left); break;
                case SDLK_RIGHT: case SDLK_D: in.nav.push_back(ui::Nav::Right); break;
                case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE:
                    if (!e.key.repeat) in.nav.push_back(ui::Nav::Accept);
                    break;
                case SDLK_ESCAPE: case SDLK_BACKSPACE:
                    if (!e.key.repeat) in.nav.push_back(ui::Nav::Back);
                    break;
                case SDLK_Q: case SDLK_PAGEUP: if (!e.key.repeat) in.nav.push_back(ui::Nav::PrevPage); break;
                case SDLK_E: case SDLK_PAGEDOWN: if (!e.key.repeat) in.nav.push_back(ui::Nav::NextPage); break;
                default: break;
                }
                break;
            }
            }
        }
        if (!running) break;
        if (!menu && start_down >= 0 && !start_passing && now - start_down >= START_HOLD_S) open_pause();
        {   // both sticks pressed in, held: the state dump (F10 on a pad; docs/ANDROID.md phase 4)
            bool both = false;
            for (SDL_Gamepad* g : menu_pads) both |= SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_LEFT_STICK) && SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
            if (!both) { sticks_down = -1; sticks_fired = false; }
            else if (sticks_down < 0) sticks_down = now;
            else if (!sticks_fired && now - sticks_down >= DUMP_HOLD_S) { sticks_fired = true; dump_now(); }
        }
        {
            std::lock_guard<std::mutex> l(input_mutex);
            controls.racing = module.pad_racing();   // the Special action holds START in a race only
            controls.next_view = module.next_view();
            controls.set_playing(mode == GAME);
            controls.update(keyed, dt);
            force.update(controls.steer_device(), controls.gamepads(), motor_now, mode == GAME);
        }
        // a game whose cabinet takes the mouse: held by the window in play, let go in the menus
        if (controls.mouse_held() != SDL_GetWindowRelativeMouseMode(win)) SDL_SetWindowRelativeMouseMode(win, controls.mouse_held());

        // the game's news (Cab603: linked play's lobby; the link lost or not started: back to the menu)
        if (!module.frame_input(now)) continue;
        if (fe.editing() != SDL_TextInputActive(win)) {
            if (fe.editing()) SDL_StartTextInput(win);
            else SDL_StopTextInput(win);
        }

        // the game thread loaded the menu's Game: its logo, its window title, its options
        if (switched) {
            switched = false;
            cur_set = board.cfg.set;
            fe.game = cur_set;
            module.game_changed();
            save_settings();
            load_logo(cur_set);
            prep_add();   // its logo, when missing (a job once a run)
            layout();
            gpu.set_ui_atlas(canvas.atlas().data(), canvas.atlas_w(), canvas.atlas_h());
            SDL_SetWindowTitle(win, window_title(cur_set).c_str());
            set_output(pw, ph);
        }

        // what the Preparer makes (TECHNICAL 16, "One preparing step"): a logo
        // run to its title captured here; the PREPARE screen's rows
        {
            const std::string pc = prep.take_pieces();   // a game's font and title picture, before its logo
            if (!pc.empty() && pc == cur_set) { load_logo(cur_set); layout(); gpu.set_ui_atlas(canvas.atlas().data(), canvas.atlas_w(), canvas.atlas_h()); }
            const std::string lg = take_logo();
            if (menu) title_refresh();
            if (title_sheets_used) { sheet_drawn = ~0ull; title_sheets_used = false; }
            if (!lg.empty()) {
                sheet_drawn = ~0ull;   // the game's sheets sent again with its next frame
                if (lg == cur_set) {
                    load_logo(cur_set);
                    if (have_logo) ui::play_pop(std::min(float(settings.volume) / 100.0f, 1.0f));   // the new logo appears: pop
                    layout();
                    gpu.set_ui_atlas(canvas.atlas().data(), canvas.atlas_w(), canvas.atlas_h());
                }
            }
            prep_view(now);
            board_hold = fe.on_prepare();   // the board waits: the makers have the CPU
        }

        if (menu) {
            // ---- the front end
            // the left stick and the D-pad step through the menus (held: with repeat; any pad)
            bool pad_sideways = false;   // a pad's D-pad (or a stick that steps) left / right: the course select's wheel leaves it be
            // our course select: a left stick that steers is read by its place
            // (as the wheel, Daytona's way), not stepped by
            const bool stick_placed = fe.on_game_screen() && controls.steer_on_left_stick();
            {
                bool dirs[4] = {false, false, false, false};
                for (SDL_Gamepad* g : menu_pads) {
                    float ax = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX) / 32767.0f, ay = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY) / 32767.0f;
                    if (stick_placed) ax = 0;
                    pad_sideways |= std::abs(ax) > 0.25f || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
                    dirs[0] |= ay < -0.55f || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP);
                    dirs[1] |= ay > 0.55f || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
                    dirs[2] |= ax < -0.55f || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
                    dirs[3] |= ax > 0.55f || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
                }
                const ui::Nav navs[4] = {ui::Nav::Up, ui::Nav::Down, ui::Nav::Left, ui::Nav::Right};
                for (int d = 0; d < 4; d++) {
                    if (!dirs[d]) { stick_hold[d] = 0; continue; }
                    float before = stick_hold[d];
                    stick_hold[d] += dt;
                    if (before == 0 || (before > 0.4f && int((stick_hold[d] - 0.4f) / 0.11f) != int((before - 0.4f) / 0.11f))
                        || (before <= 0.4f && stick_hold[d] > 0.4f)) {
                        in.nav.push_back(navs[d]);
                        in.pad = true;
                    }
                }
            }
            // a stick or trigger pushed far (for changing the controls)
            for (SDL_Gamepad* g : menu_pads) {
                auto& prev = axis_prev[SDL_GetGamepadID(g)];
                for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++) {
                    float v = float(SDL_GetGamepadAxis(g, SDL_GamepadAxis(a))) / 32767.0f;
                    const char* name = SDL_GetGamepadStringForAxis(SDL_GamepadAxis(a));
                    bool trigger = a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
                    if (name && v > 0.6f && prev[size_t(a)] <= 0.6f) { in.pad_name = std::string(name) + (trigger ? "" : "+"); in.pad = true; }
                    if (name && !trigger && v < -0.6f && prev[size_t(a)] >= -0.6f) { in.pad_name = std::string(name) + "-"; in.pad = true; }
                    prev[size_t(a)] = v;
                }
            }
            // wheels and other joysticks, for changing the controls
            if (fe.capturing()) { std::string j = controls.joystick_moved(); if (!j.empty()) in.pad_name = j; }
            else controls.joystick_moved();   // keeps its record of where they rest
            if (fe.on_game_screen()) module.screen_input(controls.wheel_alone(), controls.go_pressed(), controls.start_on() || pad_start_held, pad_sideways, in);   // (Cab603: our course select's wheel, START, accelerator)
            if (fe.on_roms() && !roms_open) roms_start();   // opened: roms/ (and the zips given) looked in again
            roms_open = fe.on_roms();
            if (fe.on_roms() || roms.busy()) {
                if (roms_update()) {   // more games made: the main menu's Game row
                    games_made();
                    fe.games = games;
                    prep_add();   // what is made from the new games, now
                    prep_view(now);
                    if (!fe.prep.done && fe.on_roms()) fe.show_prepare(false);
                }
            }
            fe.hdr_offered = gpu.hdr_rows() && screen_hdr();
            ui::Request rq = fe.update(dt, in);
            if (arcade_restart && !fe.on_arcade_screen()) { arcade_restart = false; if (!played) restart = true; }
            switch (rq) {
            case ui::Request::Play: enter_game(); break;
            case ui::Request::Resume: enter_game(); break;
            case ui::Request::Game: module.request(now); break;   // the game's own (Cab603's: games/cab_asks.h)
            case ui::Request::QuitToMenu:
                module.quit_to_menu();   // (Cab603: a linked race ends; the others see the link lost)
                restart = true;   // the board starts again behind the menu
                mode = MENU;
                fe.show_main();
                break;
            case ui::Request::Quit: running = false; break;
            case ui::Request::PrepareLeft: break;   // the jobs go on in the background
            case ui::Request::SettingsChanged:
                if (settings.fullscreen != stored.fullscreen) keep_fullscreen = false;
                if (settings.widescreen != stored.widescreen) keep_widescreen = false;
                if (bool(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != settings.fullscreen) SDL_SetWindowFullscreen(win, settings.fullscreen);
                set_output(pw, ph);
                layout();   // the resolution may have changed the menus' size
                apply_volume();
                apply_mix();
                module.settings_changed();
                save_settings();
                break;
            case ui::Request::ArcadeChanged:
                module.arcade_changed();
                save_settings();
                // not yet played since it started: the board starts again with them behind the menu
                if (mode == MENU && !played) arcade_restart = true;
                break;
            case ui::Request::ControlsChanged:
                controls.rebind(settings);
                force.set(settings.force_strength, settings.pad_rumble, settings.force_reverse);
                save_settings();
                break;
            case ui::Request::GameChanged:
                save_settings();
                module.game_chosen();
                change_game();
                break;
            case ui::Request::RomsChoose: roms_choose(); break;
            case ui::Request::RomsLook: roms_start(); break;
            case ui::Request::DriverInstall:
#ifdef __ANDROID__
                driver_choose();
#endif
                break;
            case ui::Request::DriverRemove:
#ifdef __ANDROID__
                if (plat::gpu_driver::Driver d; plat::gpu_driver::find(drivers_root, settings.gpu_driver, d)) {
                    const bool ok = plat::gpu_driver::remove(drivers_root, d.dir);
                    fe.drivers.status = ok ? "Removed: " + d.label() + "." + (driver_used == d.label() ? " The phone's own driver from the next start." : "")
                                           : "Not removed: " + d.label() + ".";
                }
                settings.gpu_driver.clear();
                save_settings();
                drivers_view();
#endif
                break;
            case ui::Request::None: break;
            }
            if (!running) break;
            if (mode == GAME) continue;   // the game takes over from the next frame

            canvas.begin(float(now));
            {   // where the arcade's 496x384 lies (our course select draws at its pixels)
                float ax, ay, aw, ah;
                gpu.game_area(ax, ay, aw, ah);
                canvas.game_area = {ax, ay, ah / 384.0f};
            }
            fe.draw(canvas, float(now), mode == PAUSED || select_over);
            if (!select_over) {
                {
                    // paused: the game's last picture under the menu
                    std::lock_guard<std::mutex> l(sheet_mutex);
                    const Published& f = slots[slot_use];
                    if (mode == PAUSED && f.scene) {
                        bool changed = sheet_version != sheet_drawn;
                        sheet_drawn = sheet_version;
                        gpu.set_layers(below.data(), above.data(), int(below.size() / 384));
                        gpu.draw(f.scene.get(), sheet0.data(), sheet1.data(), changed, &canvas.frame());
                    } else {
                        gpu.draw(nullptr, nullptr, &canvas.frame());
                    }
                }
                ui_shot(now);
                gpu.present();
                continue;
            }
            // the game's screen: drawn over its board's picture, which runs on under it (below)
        }

        // ---- the game: the newest finished frame; none new: nothing to draw yet
        gpu.wait_ready();   // (before the frame and the smoothing's moment are chosen: the picture is that much newer)
        bool fresh = false;
        {
            std::lock_guard<std::mutex> l(slot_mutex);
            if (slot_new) { std::swap(slot_use, slot_ready); slot_new = false; fresh = true; }
        }
        // smoothing: draw at every refresh (the present waits for it), the
        // 3D moved between the last two scenes; the 2D only when new
        static const bool no_smooth_env = getenv("M3_NO_SMOOTH") != nullptr;   // debug; read once (never getenv per picture)
        const bool smooth = settings.smooth && !unthrottled && !no_smooth_env;
        const bool between = smooth && sm[1] && sm[2] && slots[slot_use].scene == sm[2];
        static int layers_w_drawn = 0;
        if (!fresh && !shot_now && !(between && layers_w_drawn == gpu.layer_width())) { SDL_DelayPrecise(1000000); continue; }
        game_secs += dt;
        presents++;
        {   // the slow-play report, picture thread: pictures under half the board's rate over a 5 s stretch
            static double w_start = -1, w_tiles = 0, w_gpu = 0;
            static uint64_t w_presents = 0, w_frames = 0;
            const double tn = clock_s();
            if (mode == GAME) {
                if (w_start < 0) { w_start = tn; w_tiles = t_tiles; w_gpu = t_gpu; w_presents = presents; w_frames = frames_run; }
                else if (tn - w_start >= 5) {
                    const double pics = double(presents - w_presents) / (tn - w_start);
                    if (pics < m3::Model3::FRAME_HZ / 2 && !unthrottled) {
                        const double n = std::max<double>(1, double(presents - w_presents));
                        char line[300];
                        snprintf(line, sizeof line, "%s slow pictures: %.1f a second over %.1f s (the board %.1f frames a second); tile layers %.1f ms, renderer %.1f ms a picture",
                                 slow_stamp().c_str(), pics, tn - w_start, double(frames_run - w_frames) / (tn - w_start),
                                 (t_tiles - w_tiles) / n * 1e3, (t_gpu - w_gpu) / n * 1e3);
                        slow_note(line);
                    }
                    w_start = -1;
                }
            } else w_start = -1;
        }
        const Published& f = slots[slot_use];
        if (fresh) {
            if (f.frame < sm_frame) for (auto& p : sm) p.reset();   // the board started again
            sm_frame = f.frame;
            if (f.scene != sm[2]) {
                sm[0] = std::move(sm[1]); sm[1] = std::move(sm[2]); sm[2] = f.scene;
                sm_t[0] = sm_t[1]; sm_t[1] = sm_t[2]; sm_t[2] = f.time;
            }
        }
        double ta = clock_s();
        const auto& rs = gpu.output();
        (void)rs;
        int layer_w = gpu.layer_width();
        // the game's part of the layers changed (Cab603: our course select's photo, with the lit card)
        static int key_drawn = -1;
        const int key = module.layers_key(mode);
        if (fresh || shot_now || layer_w != layers_w_drawn || key != key_drawn) {
            below.assign(size_t(layer_w) * 384, 0);
            above.assign(size_t(layer_w) * 384, 0);
            m3::TileSrc src = f.tiles.src();
            m3::TileGen::draw(src, false, below.data(), layer_w);
            module.below(f.extra.get(), f.scene.get(), below.data(), layer_w, mode);   // (Cab603: SB's sky, our course select's photo)
            key_drawn = key;
            uint8_t moving[384] = {};
            m3::TileGen::draw(src, true, above.data(), layer_w, moving);
            module.above(f.extra.get(), above.data(), layer_w);   // (Cab603: a Scud course's map on the car select's badge)
            gpu.set_layers(below.data(), above.data(), layer_w, moving, module.overlay(f.extra.get(), layer_w));   // (Cab603: SB's bowling)
            layers_w_drawn = layer_w;
        }
        double tb = clock_s();
        t_tiles += tb - ta;
        // the picture shown is the moment a frame before now, between the
        // two scenes that arrived either side of it (by their arrival
        // times: measured, they give steadier motion than the arcade's
        // clock, which the board can run behind)
        const m3::Scene* shown = f.scene.get();
        const bool blur = gpu.motion_blur();   // (TECHNICAL 5t)
        if (blur && !smooth && sm[1] && sm[2] && f.scene == sm[2] && sm_t[2] - sm_t[1] < 3 * frame_s) {
            if (m3::scene_between(*sm[1], *sm[2], 1.0f, sm_out, true)) shown = &sm_out;
        } else if (smooth && sm[1] && sm[2] && f.scene == sm[2]) {
            const double target = clock_s() - frame_s;
            int k = sm[0] && target < sm_t[1] ? 0 : 1;   // the pair sm[k], sm[k + 1]
            double span = sm_t[k + 1] - sm_t[k];
            double t = span > 0 ? (target - sm_t[k]) / span : 1.0;
            static const bool print_smooth_t = getenv("M3_PRINT_SMOOTH_T") != nullptr;   // debug
            if (print_smooth_t) fprintf(stderr, "frame %llu fresh %d pair %d span %.4f t %.3f\n", (unsigned long long)f.frame, int(fresh), k, span, t);   // debug
            if (t <= 0.0 && !blur) shown = sm[k].get();
            else if ((t < 0.999 || blur) && span < 3 * frame_s && m3::scene_between(*sm[k], *sm[k + 1], float(t), sm_out, blur)) { shown = &sm_out; smooth_draws++; }
            else shown = sm[k + 1].get();
        }
        const m3::UiFrame* overlay = nullptr;
        fps_frames++;
        Uint64 tn = SDL_GetPerformanceCounter();
        if (tn - fps_t > freq / 2) {
            fps_shown = float(double(fps_frames) * double(freq) / double(tn - fps_t));
            fps_t = tn; fps_frames = 0;
        }
        const bool note_on = now < note_until;
        if (select_over) overlay = &canvas.frame();   // our course select (drawn above)
        else if (settings.show_fps || note_on) {
            canvas.begin(float(now));
            float s = canvas.s(), y = 20 * s;
            auto pill = [&](const char* b) {   // a line in the top right corner
                float tw = canvas.measure(ui::SMALL, b);
                float x = canvas.W() - tw - 44 * s;
                canvas.rect(x - 16 * s, y, tw + 32 * s, 36 * s, ui::Color(0.02f, 0.04f, 0.08f, 0.6f), 18 * s);
                canvas.text(ui::SMALL, x, y + (36 * s - canvas.line_h(ui::SMALL)) * 0.5f, b, ui::Color(1, 1, 1, 0.85f));
                y += 48 * s;
            };
            if (settings.show_fps) {
                char b[32];
                snprintf(b, sizeof b, "%.0f fps", double(fps_shown));
                pill(b);
            }
            if (note_on) pill(corner_note.c_str());
            overlay = &canvas.frame();
        }
        {
            std::lock_guard<std::mutex> l(sheet_mutex);
            bool changed = sheet_version != sheet_drawn;
            sheet_drawn = sheet_version;
            static const m3::Scene empty_scene;
            // sheet pages 2-3: the game's (Cab603: the newest scene's pack, a Scud course's, else the dome's)
            const uint16_t* pages[2] = {nullptr, nullptr};
            std::shared_ptr<const void> hold;
            const void* want_sheets = module.graft_sheets(f.scene.get(), pages, hold);
            if (want_sheets && want_sheets != sheets_given) {
                gpu.graft_sheet[0] = pages[0];
                gpu.graft_sheet[1] = pages[1];
                gpu.graft_dirty = true;
                sheets_given = want_sheets;
                sheets_hold = std::move(hold);   // the renderer may read the sheets again (kept alive)
            }
            gpu.draw(shown ? shown : &empty_scene, sheet0.data(), sheet1.data(), changed, overlay);
        }

        bool shot_frame = false;
        for (uint64_t fr : shot_at) if (fr > last_shot_frame && fr <= f.frame) shot_frame = true;
        if (shot_now || shot_frame) {
            last_shot_frame = f.frame;
            std::string dir = !dump_pic_dir.empty() ? dump_pic_dir : shot_dir.empty() ? save + "/shots" : shot_dir;
            plat::make_dir(dir);
            std::vector<uint32_t> px;
            gpu.read_back(px);
            char name[64];
            snprintf(name, sizeof name, "/f%06llu.png", (unsigned long long)f.frame);
            std::string path = dump_pic_dir.empty() ? dir + name : dir + "/picture.png";
            if (!dump_pic_dir.empty()) note_until = clock_s() + 4;   // the dump's note after its picture
            dump_pic_dir.clear();
            if (write_png(path.c_str(), px.data(), rs.width, rs.height)) printf("picture: %s\n", path.c_str());
            shot_now = false;
        }
        ui_shot(now);
        gpu.present();
        t_gpu += clock_s() - tb;
        {   // M3_PICTURE_MS=N: at most a picture every N ms (a test switch: the board's speed against the picture thread's load)
            static const double gap = getenv("M3_PICTURE_MS") ? atof(getenv("M3_PICTURE_MS")) / 1e3 : 0;
            static double last = 0;
            const double t = clock_s();
            if (gap > 0 && t - last < gap) SDL_DelayPrecise(Uint64((gap - (t - last)) * 1e9));
            last = clock_s();
        }
    }
    running = false;
    game.join();
    scenes.stop();
    module.stop();
    printf("time: game thread: board %.1f s, 3D scene %.1f s, hand-over %.1f s; picture thread: tile layers %.1f s, renderer %.1f s; "
           "%llu pictures, texture sheets changed %llu times\n",
           t_board, t_scene, t_publish, t_tiles, t_gpu, (unsigned long long)presents, (unsigned long long)sheet_version);
    if (!scene_inline)
        printf("scene thread: building %.1f s; the game thread's copies %.1f MB (in its 3D scene time), %llu scenes replaced before they were built\n",
               scenes.stats().first, double(copy_bytes) / 1048576.0, (unsigned long long)scenes.stats().second);
    printf("motion smoothing: %llu pictures drawn between the board's\n", (unsigned long long)smooth_draws);
    const uint64_t nf = frames_run;
    if (!unthrottled) printf("time dropped for running slow: %.2f s; frames run late: %llu\n", dropped_s, (unsigned long long)behind_frames);
    printf("%llu game frames in %.1f s (%.1f%% of arcade speed); %.1f s shown\n", (unsigned long long)nf, clock_s(),
           100.0 * double(nf) / (std::max(clock_s(), 1e-6) * m3::Model3::FRAME_HZ), game_secs);
    if (module.link() == Link::NONE) board.save_nvram(game_save(board.cfg.set));   // linked, the EEPROM is the link's: the player's own stays saved
    save_settings();
    board.jit.reset();   // its worker threads stop and the blocks cache is written
    if (audio) SDL_DestroyAudioStream(audio);
    if (audio_wav)
        if (FILE* w = fopen(audio_wav, "wb")) {
            uint32_t bytes = uint32_t(audio_sent.size() * 2), rate = 44100;
            auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, w); };
            auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, w); };
            fwrite("RIFF", 1, 4, w); u32(36 + bytes); fwrite("WAVEfmt ", 1, 8, w); u32(16); u16(1); u16(2);
            u32(rate); u32(rate * 4); u16(4); u16(16); fwrite("data", 1, 4, w); u32(bytes);
            fwrite(audio_sent.data(), 2, audio_sent.size(), w);
            fclose(w);
        }
    force.close();
    for (SDL_Gamepad* g : menu_pads) SDL_CloseGamepad(g);
    window.close();
    SDL_Quit();
    return 0;
}

} // namespace app
