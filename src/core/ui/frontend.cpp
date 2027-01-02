// The front end (see frontend.h).
#include "frontend.h"
#include "arcade_look.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace ui {


namespace {
Color ACCENT = Color::hex(0xFF0000);   // the menu colour (settings), set as each frame is drawn
// yellow, blue, red: Daytona USA 2's logo's (its flag's yellow and sky blue, the "2"'s red)
const uint32_t ACCENTS[3] = {0xFFFF00, 0x00A5FF, 0xFF0000};
const Color INK = Color::hex(0xF4F1EA);
const Color PANEL = Color::hex(0x0B1222, 0.74f);
// the main menu: the logo's width at the top right, the list's top (reference pixels, 1080 lines)
const float MENU_LOGO_W = 640, MENU_LIST_Y = 180;
// the arcade look's logo: top right of the 16:9 middle, over the band's end
const float ARCADE_LOGO_W = 420, MAIN_DARK = 0.62f;
float ARCADE_LOGO_X(float sx0, float safe, float s) { return sx0 + safe - 60 * s - ARCADE_LOGO_W * s; }
#ifdef __ANDROID__
const char* const QUIT_HELP = "Close the app.";
const char* const PLAY_HELP = "The arcade board, booted and in its attract: insert a coin (the pad's Back) and press Start.";
const char* const PLAY_FREE_HELP = "The arcade board, booted and in its attract, on free play: press Start.";
const char* const WIDE_HELP = "The 3D fills a wide screen; the HUD keeps the arcade's 4:3.";
const char* const DEVICE = "phone";
#else
const char* const QUIT_HELP = "Back to the desktop.";
const char* const PLAY_HELP = "The arcade board, booted and in its attract: insert a coin (5) and press start (1).";
const char* const PLAY_FREE_HELP = "The arcade board, booted and in its attract, on free play: press start (1).";
const char* const WIDE_HELP = "The 3D fills a wide screen; the HUD keeps the arcade's 4:3. F9 also switches it.";
const char* const DEVICE = "computer";
#endif
const float OUT_PLAY = 0.7f, OUT_QUIT = 0.35f, TITLE_DUR = 0.9f;
}

const std::vector<FrontEnd::Item>& FrontEnd::items_for(Screen scr) const {
    static const std::vector<Item> main_items = {
        {"Play", PLAY_HELP, BUTTON, PLAY},
        {"", "", SLOT, NONE, int(GameRows::Slot::Main)},   // the game's (Cab603: Link play)
        {"Settings", "Display and sound.", BUTTON, OPEN_SETTINGS},
        {"Game options", "", BUTTON, OPEN_ARCADE},   // ProgramText::arcade_help
        {"Controls", "", BUTTON, OPEN_CONTROLS},   // ProgramText::controls_help
        {"ROMs", "", BUTTON, OPEN_ROMS},   // its line: the game's (ProgramText::roms_help)
        {"Credits", "Who made what, and the licences.", BUTTON, OPEN_CREDITS},
        {"Quit", QUIT_HELP, BUTTON, QUIT},
    };
    static const std::vector<Item> pause_items = {
        {"Resume", "", BUTTON, RESUME},   // ProgramText::resume_help
        {"Settings", "Display and sound.", BUTTON, OPEN_SETTINGS},
        {"Game options", "The arcade's own settings (they apply when the board next starts: Main menu).", BUTTON, OPEN_ARCADE},
        {"Controls", "", BUTTON, OPEN_CONTROLS},   // ProgramText::controls_help
        {"Main menu", "Leave this game: the board starts again behind the menu.", BUTTON, QUIT_TO_MENU},
        {"Quit game", QUIT_HELP, BUTTON, QUIT},
    };
    static const std::vector<Item> settings_items = {
        {"Graphics", "", SECTION, NONE},
        {"Quality", "The picture's settings in one go, for your graphics card: lighting, textures, anti-aliasing, resolution, shadows and effects. Custom: changed one by one, below.", CHOICE, QUALITY},
        {"Resolution", "Fewer lines, scaled up: much faster on a small graphics chip, a little softer. 384p (the arcade's) and 240p are for the CRT look. Full: the screen's own.", CHOICE, RENDER_HEIGHT},
        {"3D resolution", "The 3D alone drawn smaller (faster) or larger (finer, for a strong graphics card) than the picture; the dials, the text and the menus stay sharp. 100%: as the picture. Quality leaves it alone.", CHOICE, SCALE_3D},
        {"Anti-aliasing", "Smooths the jagged edges of the 3D (multisampling). More samples cost more of the graphics card.", CHOICE, MSAA},
        {"Textures", "Smooth: distant textures without the shimmer. Sharp: also close ones upscaled (crisper; costs more GPU). Arcade: as MAME draws them.", CHOICE, TEXTURE_FILTER},
        {"Smooth motion", "The 3D drawn at your screen's refresh rate, moved between the arcade's 57.5 pictures a second (shown about a frame later). Off: the arcade's own pictures.", TOGGLE, SMOOTH},
        {"Light and shadow", "", SECTION, NONE},
        {"Lighting", "", CHOICE, LIGHTING},   // ProgramText::lighting_help (Bloom, Music and Effects: theirs)
        {"", "", SLOT, NONE, int(GameRows::Slot::Display)},   // the game's
        {"Bloom", "", TOGGLE, BLOOM},
        {"Ambient occlusion", "Soft shade where little light gets in: under the cars, along the walls and in corners. Higher is finer and costs more of the graphics card. Off: the arcade's picture.", CHOICE, AMBIENT_OCCLUSION},
        {"Motion blur", "The road and the scenery streak past with speed; your car, the cars that keep up with it and the race display stay sharp. High is longer and costs more of the graphics card. Off: the arcade's picture.", CHOICE, MOTION_BLUR},
        {"Display", "", SECTION, NONE},
#ifndef __ANDROID__   // a phone's app is always the whole screen
        {"Fullscreen", "Fill the whole screen. F11 or Alt+Enter also switch it.", TOGGLE, FULLSCREEN},
#endif
        {"Widescreen", WIDE_HELP, TOGGLE, WIDESCREEN},
        {"Picture width", "With widescreen: as wide as the screen, or no wider than 16:9 or 21:9 (bars beyond) on very wide screens.", CHOICE, MAX_ASPECT},
        {"HDR", "Lamps, flames, bright skies and the sun's glints shine brighter than the white of the dials and the text. For a screen in HDR mode.", TOGGLE, HDR},
        {"HDR white", "How bright white is, in nits: the dials, the text and the menus, and the picture with them. Around 200 suits most rooms.", CHOICE, HDR_WHITE},
        {"Show frame rate", "A small counter in the corner while you play.", TOGGLE, SHOW_FPS},
        {"Menu colour", "The colour of these menus.", CHOICE, MENU_COLOUR},
        {"CRT screen", "", SECTION, NONE},
        {"CRT look", "The look of a tube, over the menus too: scanlines, colour stripes, or in the manner of a Trinitron or JVC television. Best at 4K, with Resolution at 384p or 240p.", CHOICE, CRT_LOOK},
        {"Scanline count", "How many lines down the screen: fewer are thicker. Auto: a line for each row of a 384p or 240p picture; else 384, the arcade's, or 240 on the televisions. A small screen shows fewer.", CHOICE, CRT_LINES},
        {"Scanline gaps", "How dark and wide the gaps between the lines are.", CHOICE, CRT_GAPS},
        {"Curved screen", "The picture bent towards its edges, with round corners, as on a tube's glass. A Trinitron's sides stay straight.", CHOICE, CRT_CURVE},
        {"Sound", "", SECTION, NONE},
        {"Volume", "All of the game's sound. Above 100: louder than the game, its loudest moments held back.", SLIDER, VOLUME},
        {"Music", "", SLIDER, MUSIC_VOLUME},
        {"Effects", "", SLIDER, SFX_VOLUME},
        {"Voices", "", SLIDER, VOICE_VOLUME},
        {"Engine", "", SLIDER, ENGINE_VOLUME},
        {"", "", SLOT, NONE, int(GameRows::Slot::Sound)},     // the game's
        {"", "", SECTION, NONE},
        {"Reset to defaults", "Everything on this page back to how it came. Your controls, game options, records and ROMs stay.", BUTTON, RESET_SETTINGS},
        {"Back", "Settings are saved as you change them.", BUTTON, BACK},
    };
    static const std::vector<Item> arcade_items = {{"", "", SLOT, NONE, int(GameRows::Slot::Arcade)}};   // the game's page
    static const std::vector<Item> controls_items = [] {
        const char* bind_hint = driving_actions() || actions().wheel() ? "Select, then press the key or the button (or move a stick, wheel or pedal). Esc cancels, Delete unbinds."
                                                  : "Select, then press the key or the button (or move a stick). Esc cancels, Delete unbinds.";
        std::vector<Item> v;
        auto sec = [&](const char* name) { v.push_back({name, "", SECTION, NONE}); };
        auto bind = [&](int a) { v.push_back({action_label(a), bind_hint, BIND, BIND_ACTION, a}); };
        auto wheel_rows = [&] {
            sec("Wheel and stick");
            v.push_back({"Wheel dead zone", "How much of the wheel's middle is ignored. 0 for most wheels; more only if the car drifts with the wheel let go.", CHOICE, WHEEL_DEAD});
            v.push_back({"Wheel turn for full lock", "How far the wheel turns for the car's full lock: the whole turn, or part of it (a 900-degree wheel at 30%: 135 degrees each way). Many wheels' drivers can also set their own rotation.", CHOICE, WHEEL_RANGE});
            v.push_back({"Stick dead zone", "How much of a gamepad stick's middle is ignored.", CHOICE, STICK_DEAD});
            sec("Force feedback");
            v.push_back({"Force feedback strength", actions().force_help.empty() ? "How hard a wheel pushes back, from the cabinet's own drive board: it centres the wheel, pulls in the turns, shakes on the kerbs and kicks in a crash. The arcade's MOTOR POWER (Game options) still counts." : actions().force_help.c_str(), CHOICE, FORCE_STRENGTH});
            v.push_back({"Gamepad rumble", "Gamepads rumble on the kerbs and in crashes (as strong as the force feedback).", TOGGLE, PAD_RUMBLE});
            v.push_back({"Reverse the wheel's force", "On only if the wheel pushes away from the middle instead of back to it.", TOGGLE, FORCE_REVERSE});
        };
        if (!driving_actions()) {   // a game's own actions (set_actions): its sections in its order
            const ActionSet& t = actions();
            for (size_t s = 0; s < t.sections.size(); s++) {
                v.push_back({t.sections[s].c_str(), "", SECTION, NONE});
                for (int a = 0; a < action_count(); a++) if (t.actions[size_t(a)].section == int(s)) bind(a);
                if (s == 0 && t.wheel()) wheel_rows();
            }
            if (!t.wheel()) {
                sec("Stick");
                v.push_back({"Stick dead zone", "How much of a gamepad stick's middle is ignored.", CHOICE, STICK_DEAD});
            }
        } else {
        sec("Driving");
        for (int a : {STEER_LEFT, STEER_RIGHT, ACCEL, BRAKE}) bind(a);
        wheel_rows();
        sec("4-speed lever (MANUAL-4)");
        for (int a : {SHIFT_UP, SHIFT_DOWN, GEAR1, GEAR2, GEAR3, GEAR4}) bind(a);
        sec("View");
        for (int a : {VIEW_CHANGE, VIEW1, VIEW2, VIEW3, VIEW4}) bind(a);
        sec("Cabinet");
        for (int a : {START, SPECIAL, COIN, TEST, SERVICE}) bind(a);
        }
        sec("");
        v.push_back({"Reset to defaults", "Every key and button back to how it came.", BUTTON, RESET_BINDS});
#ifdef __ANDROID__
        v.push_back({"Back", "The pad's Start held: pause menu (a tap is the cabinet's START). Back and Start held together: a state dump.", BUTTON, BACK});
#else
        v.push_back({"Back", "Esc or the pad's Start held: pause menu (a tap is the cabinet's START). F9 widescreen, F11 fullscreen.", BUTTON, BACK});
#endif
        return v;
    }();
    static const std::vector<Item> back_only = {{"Back", "", BUTTON, BACK}};
    switch (scr) {
    case MAIN: {
        // more than one game: Play is the game's choice (left / right pick
        // the game, Enter / A / Start play it); one game: a plain button.
        // Play's line: free play (the default) or a coin first
        const bool free = rows && rows->free_play(game);
        const int at = rows && games.size() > 1 ? rows->chosen(game, games) : -1;
        int key = int(games.size()) | int(free) << 8 | (at + 1) << 9 | (rows ? rows->rows_key(game, games) : 0) << 16;
        if (key == main_key && game == main_set) return main_dyn;
        main_key = key;
        main_set = game;
        main_dyn.clear();
        std::vector<Item> expanded;
        expand(main_items, game, expanded);
        for (const Item& i : expanded) {
            if (i.id == PLAY && games.size() > 1 && rows) {
                const auto ch = rows->choices(games);
                const std::string help = at >= 0 && at < int(ch.size()) ? ch[size_t(at)].help : std::string();
                main_dyn.push_back({"Play", help + "\n" + (free ? PLAY_FREE_HELP : PLAY_HELP), CHOICE, GAME});
                continue;
            }
            main_dyn.push_back(i);
            if (i.id == PLAY && free) main_dyn.back().hint = PLAY_FREE_HELP;
            if (i.id == OPEN_ROMS) main_dyn.back().hint = program.roms_help;
            if (i.id == OPEN_ARCADE) main_dyn.back().hint = program.arcade_help;
            if (i.id == OPEN_CONTROLS) main_dyn.back().hint = program.controls_help;
        }
        return main_dyn;
    }
    case PAUSE:
        if (pause_dyn.empty()) {   // the game's own words (ProgramText), once: the program's text never changes
            pause_dyn = pause_items;
            for (Item& i : pause_dyn) {
                if (i.id == RESUME) i.hint = program.resume_help;
                if (i.id == OPEN_CONTROLS) i.hint = program.controls_help;
            }
        }
        return pause_dyn;
    case SETTINGS: {
        const std::string key = game + '\x01' + std::to_string(rows ? rows->rows_key(game, games) : -1) + '\x01' + std::to_string(int(drivers.shown))
            + '\x01' + drivers.in_use + '\x01' + drivers.status + '\x01' + settings->gpu_driver + '\x01' + (hdr_offered ? settings->hdr ? "2" : "1" : "0") + (settings->crt ? "c" : "");
        if (key == settings_key && !settings_dyn.empty()) return settings_dyn;
        settings_key = key;
        std::vector<Item> v;
        expand(settings_items, game, v);
        settings_dyn.clear();
        const std::string& news = drivers.status;   // in place of the help: the hints have two lines
        for (const Item& i : v) {
            const bool hide = (i.id == MENU_COLOUR && arcade_look(game).menu_edge)   // the game's own colours
                || (i.id == HDR && !hdr_offered) || (i.id == HDR_WHITE && !(hdr_offered && settings->hdr))
                || ((i.id == CRT_LINES || i.id == CRT_GAPS || i.id == CRT_CURVE) && !settings->crt);
            if (!hide) settings_dyn.push_back(i);
            if (i.id != MENU_COLOUR || !drivers.shown) continue;   // the last of Display's rows
            settings_dyn.push_back({"GPU driver", (news.empty() ? "Adreno and Mali GPUs: a Vulkan driver of your own (Turnip on Adreno, PanVK on Mali), used from the app's next start." : news)
                + " Now: " + drivers.in_use + ".", CHOICE, GPU_DRIVER});
            settings_dyn.push_back({"Install GPU driver\xe2\x80\xa6", news.empty() ? "Choose a driver's zip, the kind other emulators take (a meta.json beside the driver's .so)." : news, BUTTON, GPU_INSTALL});
            if (!settings->gpu_driver.empty())
                settings_dyn.push_back({"Remove GPU driver", news.empty() ? "Remove the driver chosen above; the phone's own is used from the next start." : news, BUTTON, GPU_REMOVE});
        }
        return settings_dyn;
    }
    case CONTROLS: return controls_items;
    case ARCADE: {
        if (!rows) return back_only;
        const std::string key = game + '\x01' + std::to_string(rows->rows_key(game, games));
        if (key == arcade_key && !arcade_dyn.empty()) return arcade_dyn;
        arcade_key = key;
        expand(arcade_items, game, arcade_dyn);
        if (arcade_dyn.empty()) arcade_dyn = back_only;
        return arcade_dyn;
    }
    case ROMS: case PREPARE: return live_items;
    default: return is_page(scr) && scr == screen ? live_items : back_only;
    }
}

void FrontEnd::expand(const std::vector<Item>& core, const std::string& set, std::vector<Item>& out) const {
    out.clear();
    std::vector<GameRow> g;
    for (const Item& i : core) {
        if (i.id == ENGINE_VOLUME && program.engine_help.empty()) continue;   // a game without one
        if (i.id == VOICE_VOLUME && program.voice_help.empty()) continue;
        if (i.kind != SLOT) {
            out.push_back(i);
            switch (i.id) {   // the lines a game may word its own way
            case LIGHTING: out.back().hint = program.lighting_help; break;
            case BLOOM: out.back().hint = program.bloom_help; break;
            case MUSIC_VOLUME: out.back().hint = program.music_help; out.back().label = program.music_label; break;
            case SFX_VOLUME: out.back().hint = program.effects_help; break;
            case VOICE_VOLUME: out.back().hint = program.voice_help; break;
            case ENGINE_VOLUME: out.back().hint = program.engine_help; out.back().label = program.engine_label; break;
            default: break;
            }
            continue;
        }
        if (!rows) continue;
        g.clear();
        rows->rows(GameRows::Slot(i.action), set, games, g);
        for (const GameRow& r : g) {
            if (r.id < 0) out.push_back({r.label, r.hint, BUTTON, BACK});
            else out.push_back({r.label, r.hint, r.kind, GAME_OWN, r.action, r.id, r.lit, r.press});
        }
    }
}

int FrontEnd::choice_dir(int dir, float mx) const {
    if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
    return dir ? dir : 1;
}

void FrontEnd::show_title() {
    pause_mode = false;
    stack.clear();
    screen = TITLE;
    sel = 0;
    t_screen = 0;
    title_out = title_in = -1;
    out_t = -1;
    music_fade = 0;
    hits.clear();
}

void FrontEnd::show_main() {
    pause_mode = false;
    stack.clear();
    go(MAIN, false);
    title_out = -1;
    out_t = -1;
    music_fade = 0;
}

void FrontEnd::show_pause() {
    pause_mode = true;
    stack.clear();
    go(PAUSE, false);
    title_out = -1;
    out_t = -1;
}

void FrontEnd::show_screen(GameScreen* gs) {
    pause_mode = false;
    stack.clear();
    game_screen = gs;
    go(OWN_SCREEN, false);
    title_out = -1;
    out_t = -1;
}

void FrontEnd::show_roms(bool first) {
    pause_mode = false;
    stack.clear();
    roms_first = first;
    if (!first) stack.push_back(MAIN);
    go(ROMS, false);
    title_out = -1;
    out_t = -1;
}

void FrontEnd::show_prepare(bool first) {
    if (screen == PREPARE) return;
    pause_mode = false;
    if (first) stack.clear();
    ask_on = false;
    go(PREPARE, !first);
    title_out = -1;
    out_t = -1;
}

void FrontEnd::leave_prepare() {
    if (stack.empty()) { show_title(); return; }
    Screen prev = stack.back();
    stack.pop_back();
    if (prev == TITLE) show_title();
    else if (prev == PAUSE) show_pause();
    else {
        go(prev, false);
        // back on the Game row (the pop-up's OK) or the ROMs page's rows
        for (size_t i = 0; i < items().size(); i++)
            if (items()[i].id == GAME) sel = int(i);
    }
}

void FrontEnd::go(Screen s, bool push) {
    if (push) stack.push_back(screen);
    screen = s;
    t_screen = 0;
    edit_on = false;
    if (is_page(s) || s == ROMS || s == PREPARE) rebuild_live();
    sel = first_selectable(0, 1);
    hl_y = -1;
    item_anim.assign(items().size(), 0.0f);
    knob_anim.assign(items().size(), -1.0f);
    hits.clear();
    tab_hits.clear();
    capture = -1;
    scroll = scroll_target = 0;
}

std::vector<FrontEnd::Screen> FrontEnd::pages() const {
    // only a page opened straight from the main menu (or the pause menu)
    if (stack.size() != 1 || (stack[0] != MAIN && stack[0] != PAUSE)) return {};
    std::vector<Screen> v;
    if (stack[0] == PAUSE) v = {SETTINGS, ARCADE, CONTROLS};
    else {
        for (int p = 0; rows && p < rows->page_count(); p++)   // the game's tabs first
            if (rows->page(p).tab && rows->page(p).parent < 0) v.push_back(Screen(GAME_PAGE + p));
        for (Screen p : {SETTINGS, ARCADE, CONTROLS, ROMS, CREDITS}) v.push_back(p);
    }
    if (std::find(v.begin(), v.end(), screen) == v.end()) return {};
    return v;
}

void FrontEnd::step_page(int dir) {
    std::vector<Screen> v = pages();
    if (v.empty()) return;
    int n = int(v.size());
    int i = int(std::find(v.begin(), v.end(), screen) - v.begin());
    Screen to = v[size_t(((i + dir) % n + n) % n)];
    go(to, false);
    if (is_page(to) && rows) { rows->page_shown(int(to) - GAME_PAGE); rebuild_live(); }   // the stack keeps the main menu: Back goes there, to this page's row
}


void FrontEnd::back() {
    if (screen == PAUSE) { start_out(Request::Resume, 0.12f, false); return; }
    if (is_page(screen) && rows) {
        const Request r = rows->page_back(int(screen) - GAME_PAGE);
        if (r != Request::None) pending = r;
    }
    if (screen == ROMS && roms_first) return;   // nowhere to go back to
    if (screen == PREPARE) { leave_prepare(); pending = Request::PrepareLeft; return; }   // Back: on in the background
    if (screen == MAIN) {   // Back on the main menu closes it: the title (the music goes on)
        const float level = music_fade;
        show_title();
        music_fade = level;
        title_in = 0;
        return;
    }
    if (stack.empty()) return;
    Screen prev = stack.back();
    stack.pop_back();
    Screen from = screen;
    go(prev, false);
    // come back to the item that opened the screen
    if (is_page(from)) {
        const int want = game_page(from).opener;
        for (size_t i = 0; i < items().size(); i++)
            if (items()[i].id == GAME_OWN && items()[i].game_id == want) sel = int(i);
        return;
    }
    Id want = from == SETTINGS ? OPEN_SETTINGS : from == CONTROLS ? OPEN_CONTROLS : from == ARCADE ? OPEN_ARCADE : from == ROMS ? OPEN_ROMS : OPEN_CREDITS;
    for (size_t i = 0; i < items().size(); i++)
        if (items()[i].id == want) sel = int(i);
}

FrontEnd::Screen FrontEnd::root_page(Screen s) const {
    for (int n = 0; n < 8 && is_page(s); n++) {
        const int parent = game_page(s).parent;
        if (parent < 0) return s;
        s = Screen(GAME_PAGE + parent);
    }
    return s;
}

bool FrontEnd::opens(const Item& row, Screen p) const {
    if (is_page(p)) return row.id == GAME_OWN && row.game_id == game_page(root_page(p)).opener;
    switch (p) {
    case SETTINGS: return row.id == OPEN_SETTINGS;
    case ARCADE: return row.id == OPEN_ARCADE;
    case CONTROLS: return row.id == OPEN_CONTROLS;
    case ROMS: return row.id == OPEN_ROMS;
    case CREDITS: return row.id == OPEN_CREDITS;
    default: return false;
    }
}

void FrontEnd::start_out(Request r, float dur, bool music) {
    out_req = r;
    out_t = 0;
    out_dur = dur;
    out_music = music;
}

int FrontEnd::first_selectable(int from, int dir) const {
    const auto& it = items();
    int n = int(it.size());
    for (int k = 0; k < n; k++) {
        int i = ((from + k * dir) % n + n) % n;
        if (selectable(it[size_t(i)].kind)) return i;
    }
    return 0;
}

int FrontEnd::quality_level() const {
    for (int l = 0; l < Settings::QUALITY_COUNT; l++)
        if (settings->quality_is(l) && (!rows || rows->quality_is(l))) return l;
    return -1;
}

// Lowest .. Highest, round; with a Custom left in this run, that one too (after Highest)
void FrontEnd::step_quality(int dir) {
    int at = quality_level();
    if (at < 0) {
        custom = *settings;
        custom_kept = true;
        if (rows) rows->keep_quality();
        at = Settings::QUALITY_COUNT;
    }
    const int n = Settings::QUALITY_COUNT + int(custom_kept);
    const int to = (at + dir + n) % n;
    if (to < Settings::QUALITY_COUNT) {
        settings->set_quality(to);
        if (rows) rows->set_quality(to);
        return;
    }
    settings->lighting = custom.lighting; settings->texture_filter = custom.texture_filter; settings->msaa = custom.msaa;
    settings->render_height = custom.render_height; settings->bloom = custom.bloom; settings->ao = custom.ao;
    if (rows) rows->restore_quality();
}

std::string FrontEnd::value_text(const Item& it) const {
    switch (it.id) {
    case QUALITY: { const int l = quality_level(); return l < 0 ? "Custom" : Settings::QUALITIES[l].name; }
    case GAME_OWN: {
        if (!rows) return std::string();
        if (it.kind == EDIT) { const std::string* t = rows->edit_text(it.game_id); return t ? *t : std::string(); }
        return rows->value_text(game, it.game_id, it.action);
    }
    case VOLUME: return std::to_string(settings->volume);
    case MUSIC_VOLUME: return std::to_string(settings->music_volume);
    case SFX_VOLUME: return std::to_string(settings->sfx_volume);
    case VOICE_VOLUME: return std::to_string(std::max(settings->voice_volume, 0));
    case ENGINE_VOLUME: return std::to_string(std::max(settings->engine_volume, 0));
    case WHEEL_DEAD: return std::to_string(settings->wheel_dead_zone) + "%";
    case STICK_DEAD: return std::to_string(settings->dead_zone) + "%";
    case FORCE_STRENGTH: return settings->force_strength <= 0 ? "Off" : std::to_string(settings->force_strength) + "%";
    case WHEEL_RANGE: return settings->wheel_range >= 100 ? "Whole turn" : std::to_string(settings->wheel_range) + "% of the turn";
    case MAX_ASPECT: {
        static const char* names[] = {"Whole screen", "16:9 at most", "21:9 at most"};
        return names[std::clamp(settings->max_aspect, 0, 2)];
    }
    case LIGHTING: return settings->lighting ? "Enhanced" : "Arcade";
    case TEXTURE_FILTER: {
        static const char* names[] = {"Arcade", "Smooth", "Sharp"};
        return names[std::clamp(settings->texture_filter, 0, 2)];
    }
    case MSAA: return settings->msaa <= 1 ? "Off" : std::to_string(settings->msaa) + "x";
    case RENDER_HEIGHT: return settings->render_height <= 0 ? "Full" : std::to_string(settings->render_height) + "p";
    case HDR_WHITE: return std::to_string(settings->hdr_white) + " nits";
    case CRT_LOOK: { static const char* const names[5] = {"Off", "Scanlines", "Colour stripes", "Trinitron", "JVC"}; return names[std::clamp(settings->crt, 0, 4)]; }
    case CRT_LINES: return settings->crt_lines ? std::to_string(settings->crt_lines) : "Auto";
    case CRT_GAPS: { static const char* const names[3] = {"Thin", "Normal", "Thick"}; return names[std::clamp(settings->crt_gaps, 0, 2)]; }
    case CRT_CURVE: { static const char* const names[3] = {"Off", "Slight", "Full"}; return names[std::clamp(settings->crt_curve, 0, 2)]; }
    case MOTION_BLUR: { static const char* const names[3] = {"Off", "Low", "High"}; return names[std::clamp(settings->motion_blur, 0, 2)]; }
    case AMBIENT_OCCLUSION: { static const char* const names[4] = {"Off", "Low", "Medium", "High"}; return names[std::clamp(settings->ao, 0, 3)]; }
    case SCALE_3D: return std::to_string(settings->scale_3d) + "%";
    case GPU_DRIVER:
        for (auto& d : drivers.drivers) if (d.first == settings->gpu_driver) return d.second;
        return "System";
    case MENU_COLOUR: {
        static const char* names[] = {"Yellow", "Blue", "Red"};
        return names[std::clamp(settings->menu_colour, 0, 2)];
    }
    case GAME: {
        if (rows) {
            const auto ch = rows->choices(games);
            const int at = rows->chosen(game, games);
            if (at >= 0 && at < int(ch.size())) return ch[size_t(at)].title;
        }
        for (const auto& gm : games) if (gm.first == game) return gm.second;
        return game;
    }
    default: return "";
    }
}

bool FrontEnd::toggle_value(const Item& it) const {
    switch (it.id) {
    case GAME_OWN: return rows && rows->toggle(game, it.game_id);
    case FULLSCREEN: return settings->fullscreen;
    case WIDESCREEN: return settings->widescreen;
    case SHOW_FPS: return settings->show_fps;
    case SMOOTH: return settings->smooth;
    case BLOOM: return settings->bloom;
    case HDR: return settings->hdr;
    case PAD_RUMBLE: return settings->pad_rumble;
    case FORCE_REVERSE: return settings->force_reverse;
    default: return false;
    }
}

Request FrontEnd::activate(const Item& it, int dir, float mx) {
    switch (it.id) {
    case PLAY: start_out(Request::Play, OUT_PLAY, true); return Request::None;
    case QUIT: start_out(Request::Quit, OUT_QUIT, true); return Request::None;
    case QUIT_TO_MENU: start_out(Request::QuitToMenu, OUT_QUIT, false); return Request::None;
    case RESUME: start_out(Request::Resume, 0.12f, false); return Request::None;
    case OPEN_SETTINGS: go(SETTINGS); return Request::None;
    case OPEN_CONTROLS: go(CONTROLS); return Request::None;
    case OPEN_CREDITS: go(CREDITS); return Request::None;
    case OPEN_ARCADE: go(ARCADE); return Request::None;
    case OPEN_ROMS: roms_first = false; go(ROMS); return Request::None;
    case ROMS_CHOOSE: return roms.busy ? Request::None : Request::RomsChoose;
    case GPU_INSTALL: return Request::DriverInstall;
    case GPU_REMOVE: return settings->gpu_driver.empty() ? Request::None : Request::DriverRemove;
    case GPU_DRIVER: {   // System, then the installed ones
        const int n = int(drivers.drivers.size()) + 1;
        int i = 0;
        for (int k = 1; k < n; k++) if (drivers.drivers[size_t(k - 1)].first == settings->gpu_driver) i = k;
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        i = (i + (dir ? dir : 1) + n) % n;
        settings->gpu_driver = i ? drivers.drivers[size_t(i - 1)].first : "";
        return Request::SettingsChanged;
    }
    case ROMS_LOOK: return roms.busy ? Request::None : Request::RomsLook;
    case PREPARE_CONTINUE: leave_prepare(); return Request::PrepareLeft;
    case GAME_OWN: {
        if (!rows) return Request::None;
        PageMove mv;
        const bool pressed = it.press && !dir && !(mx >= 0 && choice_w > 0 && mx >= choice_x && mx < choice_x + choice_w);   // (not on its arrows)
        const Request r = rows->activate(game, it.game_id, it.action, it.kind == CHOICE && !pressed ? choice_dir(dir, mx) : dir, mv);
        if (mv.edit >= 0) {
            if (std::string* t = rows->edit_text(mv.edit)) { edit_on = true; edit_id = mv.edit; edit_before = *t; }
            return r;
        }
        if (mv.fade) { if (r != Request::None) start_out(r, OUT_PLAY, true); return Request::None; }
        if (mv.open >= 0) {
            const Screen to = Screen(GAME_PAGE + mv.open);
            go(to);
            rows->page_shown(mv.open);
            rebuild_live();
            sel = first_selectable(0, 1);
        } else if (mv.back) back();
        return r;
    }
    case GAME: {   // the main menu's Play: a click on its arrows or left / right change the game; else play it
        if (mx >= 0 && play_arrows_w > 0 && mx >= play_arrows_x && mx < play_arrows_x + play_arrows_w)
            dir = mx < play_arrows_x + play_arrows_w * 0.5f ? -1 : 1;
        if (!dir) { start_out(Request::Play, OUT_PLAY, true); return Request::None; }
        if (games.size() < 2 || !rows) return Request::None;
        // the game's entries (Cab603: the games made, then Daytona USA 2 + Scud)
        const auto ch = rows->choices(games);
        const int n = int(ch.size());
        if (!n) return Request::None;
        const int at = std::clamp(rows->chosen(game, games), 0, n - 1);
        const GameChoice& to = ch[size_t((at + dir + n) % n)];
        if (to.ask) {   // (Cab603: Scud's courses made first) the pop-up asks
            ask_choice = to;
            ask_quit = ask_reset = false;
            ask_on = true;
            ask_sel = 0;
            ask_t = 0;
            ask_hits.clear();
            return Request::None;
        }
        rows->choose(to);
        if (to.set == game) return Request::SettingsChanged;   // Daytona USA 2 <-> + Scud: the same board
        game = to.set;
        settings->game_set = game;
        return Request::GameChanged;
    }
    case BIND_ACTION:
        for (size_t i = 0; i < items().size(); i++)
            if (items()[i].id == BIND_ACTION && items()[i].action == it.action) capture = int(i);
        capture_t = 0;
        return Request::None;
    case RESET_BINDS: settings->bind = Bindings(); return Request::ControlsChanged;
    case RESET_SETTINGS:
        ask_reset = ask_on = true;
        ask_quit = false;
        ask_sel = 1;   // on Cancel, as Quit?
        ask_t = 0;
        ask_hits.clear();
        return Request::None;
    case BACK: back(); return Request::None;
    case QUALITY: step_quality(choice_dir(dir, mx)); return Request::SettingsChanged;
    case FULLSCREEN: settings->fullscreen = !settings->fullscreen; return Request::SettingsChanged;
    case WIDESCREEN: settings->widescreen = !settings->widescreen; return Request::SettingsChanged;
    case SHOW_FPS: settings->show_fps = !settings->show_fps; return Request::SettingsChanged;
    case SMOOTH: settings->smooth = !settings->smooth; return Request::SettingsChanged;
    case BLOOM: settings->bloom = !settings->bloom; return Request::SettingsChanged;
    case HDR: settings->hdr = !settings->hdr; return Request::SettingsChanged;
    case WHEEL_DEAD: case STICK_DEAD: case WHEEL_RANGE: {
        static const int dead_steps[] = {0, 2, 5, 10, 15, 20, 25, 30};
        static const int range_steps[] = {20, 25, 30, 40, 50, 60, 70, 80, 90, 100};
        const bool range = it.id == WHEEL_RANGE;
        const int* steps = range ? range_steps : dead_steps;
        const int n = range ? 10 : 8;
        int& v = it.id == WHEEL_DEAD ? settings->wheel_dead_zone : it.id == STICK_DEAD ? settings->dead_zone : settings->wheel_range;
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        if (!dir) dir = 1;
        int i = 0;
        while (i < n - 1 && steps[i] < v) i++;   // the nearest step at or above
        v = steps[(i + dir + n) % n];
        return Request::ControlsChanged;
    }
    case FORCE_STRENGTH: {
        static const int steps[] = {0, 25, 40, 55, 70, 85, 100};
        const int n = 7;
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        if (!dir) dir = 1;
        int i = 0;
        while (i < n - 1 && steps[i] < settings->force_strength) i++;
        settings->force_strength = steps[(i + dir + n) % n];
        return Request::ControlsChanged;
    }
    case PAD_RUMBLE: settings->pad_rumble = !settings->pad_rumble; return Request::ControlsChanged;
    case FORCE_REVERSE: settings->force_reverse = !settings->force_reverse; return Request::ControlsChanged;
    case MAX_ASPECT:
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        settings->max_aspect = (settings->max_aspect + (dir ? dir : 1) + 3) % 3;
        return Request::SettingsChanged;
    case LIGHTING:
        settings->lighting = !settings->lighting;
        return Request::SettingsChanged;
    case TEXTURE_FILTER:
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        settings->texture_filter = (std::clamp(settings->texture_filter, 0, 2) + (dir ? dir : 1) + 3) % 3;
        return Request::SettingsChanged;
    case MSAA: {
        static const int steps[] = {1, 2, 4, 8};
        int i = settings->msaa >= 8 ? 3 : settings->msaa >= 4 ? 2 : settings->msaa >= 2 ? 1 : 0;
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        settings->msaa = steps[(i + (dir ? dir : 1) + 4) % 4];
        return Request::SettingsChanged;
    }
    case RENDER_HEIGHT: {
        const int n = int(std::size(Settings::RENDER_HEIGHTS));
        const int i = int(std::find(std::begin(Settings::RENDER_HEIGHTS), std::end(Settings::RENDER_HEIGHTS), settings->render_height) - std::begin(Settings::RENDER_HEIGHTS));
        settings->render_height = Settings::RENDER_HEIGHTS[(i + choice_dir(dir, mx) + n) % n];
        return Request::SettingsChanged;
    }
    case SCALE_3D: {
        const int n = int(std::size(Settings::SCALES_3D));
        const int i = int(std::find(std::begin(Settings::SCALES_3D), std::end(Settings::SCALES_3D), settings->scale_3d) - std::begin(Settings::SCALES_3D));
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        settings->scale_3d = Settings::SCALES_3D[(i + (dir ? dir : 1) + n) % n];
        return Request::SettingsChanged;
    }
    case HDR_WHITE: {
        const int n = int(std::size(Settings::HDR_WHITES));
        const int i = int(std::find(std::begin(Settings::HDR_WHITES), std::end(Settings::HDR_WHITES), settings->hdr_white) - std::begin(Settings::HDR_WHITES));
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        settings->hdr_white = Settings::HDR_WHITES[(i + (dir ? dir : 1) + n) % n];
        return Request::SettingsChanged;
    }
    case CRT_LOOK: settings->crt = (settings->crt + choice_dir(dir, mx) + 5) % 5; return Request::SettingsChanged;
    case CRT_LINES: {
        const int n = int(std::size(Settings::CRT_LINES));
        const int i = int(std::find(std::begin(Settings::CRT_LINES), std::end(Settings::CRT_LINES), settings->crt_lines) - std::begin(Settings::CRT_LINES));
        settings->crt_lines = Settings::CRT_LINES[(i + choice_dir(dir, mx) + n) % n];
        return Request::SettingsChanged;
    }
    case CRT_GAPS: settings->crt_gaps = (settings->crt_gaps + choice_dir(dir, mx) + 3) % 3; return Request::SettingsChanged;
    case CRT_CURVE: settings->crt_curve = (settings->crt_curve + choice_dir(dir, mx) + 3) % 3; return Request::SettingsChanged;
    case MOTION_BLUR: settings->motion_blur = (settings->motion_blur + choice_dir(dir, mx) + 3) % 3; return Request::SettingsChanged;
    case AMBIENT_OCCLUSION:
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        settings->ao = (settings->ao + (dir ? dir : 1) + 4) % 4;
        return Request::SettingsChanged;
    case MENU_COLOUR:
        if (mx >= 0 && choice_w > 0) dir = mx < choice_x + choice_w * 0.4f ? -1 : 1;
        settings->menu_colour = (settings->menu_colour + (dir ? dir : 1) + 3) % 3;
        return Request::SettingsChanged;
    case VOLUME: case MUSIC_VOLUME: case SFX_VOLUME: case VOICE_VOLUME: case ENGINE_VOLUME: {
        int& v = it.id == VOLUME ? settings->volume : it.id == MUSIC_VOLUME ? settings->music_volume : it.id == VOICE_VOLUME ? settings->voice_volume : it.id == ENGINE_VOLUME ? settings->engine_volume : settings->sfx_volume;
        if (mx >= 0 && slider_w > 0 && mx >= slider_x - 12 && mx <= slider_x + slider_w + 12)
            v = std::clamp(int(std::lround((mx - slider_x) / slider_w * float(slider_max(it.id) / 5))) * 5, 0, slider_max(it.id));
        else if (dir) v = std::clamp(v + dir * 5, 0, slider_max(it.id));
        else return Request::None;
        return Request::SettingsChanged;
    }
    default: return Request::None;
    }
}

Request FrontEnd::update(float dt, const Input& in) {
    const Screen screen0 = screen;
    const int sel0 = sel, ask0 = ask_sel;
    const bool asked = ask_on, closing = out_t >= 0;
    const Request r = update_menus(dt, in);
    if (!did || closing || (in.nav.empty() && !in.any_press && !in.mouse_click && !in.mouse_moved)) return r;
    const bool back = std::find(in.nav.begin(), in.nav.end(), Nav::Back) != in.nav.end();
    if (screen != screen0 || ask_on != asked || out_t >= 0) did(back ? Did::WENT_BACK : Did::OPENED);
    else if (r != Request::None) did(Did::CHANGED);
    else if (sel != sel0 || (ask_on && ask_sel != ask0)) did(Did::MOVED);
    return r;
}

Request FrontEnd::update_menus(float dt, const Input& in) {
    frame_dt = std::min(dt, 0.1f);
    t_total += frame_dt;
    t_screen += frame_dt;
    music_fade = std::min(1.0f, music_fade + frame_dt / 2.5f);
    if (!in.nav.empty() || in.any_press) pad_hints = in.pad;
    else if (in.mouse_moved || in.mouse_click) pad_hints = false;

    // a closing fade: the request goes out when it has finished
    if (out_t >= 0) {
        out_t += frame_dt;
        if (out_t >= out_dur) {
            Request r = out_req; out_req = Request::None; out_t = -1;
            return r;
        }
        return Request::None;
    }
    if (title_out >= 0) {
        title_out += frame_dt;
        if (title_out >= TITLE_DUR) title_out = -1;
    }
    if (title_in >= 0) {
        title_in += frame_dt;
        if (title_in >= TITLE_DUR) title_in = -1;
    }
    if (screen == OWN_SCREEN) return game_screen ? game_screen->update(in, t_screen, frame_dt) : Request::None;
    if (ask_on) return update_ask(in);
    if (screen == PREPARE && prep.done && t_screen > 0.6f) { leave_prepare(); return Request::PrepareLeft; }   // all made: on by itself
    if (screen == TITLE) {
        // Back (Esc, B, the phone's back): asks before it quits; anything else opens the menu
        if (std::find(in.nav.begin(), in.nav.end(), Nav::Back) != in.nav.end()) {
            ask_quit = ask_on = true;
            ask_reset = false;
            ask_sel = 1;   // on Cancel: a press too many does not quit
            ask_t = 0;
            ask_hits.clear();
            return Request::None;
        }
        if (in.any_press || in.mouse_click) {
            go(MAIN, false);
            title_out = 0;
            title_in = -1;
        }
        return Request::None;
    }

    // waiting for the key or button for a control
    if (capture >= 0) {
        capture_t += frame_dt;
        Binding& b = settings->bind[items()[size_t(capture)].action];
        if (in.cancel || in.mouse_click || capture_t > 8.0f) { capture = -1; return Request::None; }
        if (in.clear) { b.key.clear(); b.pad.clear(); capture = -1; return Request::ControlsChanged; }
        if (!in.key_name.empty() && !key_reserved(in.key_name)) { b.key = in.key_name; capture = -1; return Request::ControlsChanged; }
        if (!in.pad_name.empty() && !pad_reserved(in.pad_name)) { b.pad = in.pad_name; capture = -1; return Request::ControlsChanged; }
        return Request::None;
    }

    if (is_page(screen) || screen == ROMS || screen == PREPARE) rebuild_live();
    // typing a game's text (an address)
    if (edit_on) {
        std::string scratch;
        std::string* t = rows ? rows->edit_text(edit_id) : nullptr;
        std::string& a = t ? *t : scratch;
        for (char ch : in.text)
            if ((isalnum((unsigned char)ch) || ch == '.' || ch == ':' || ch == '-') && a.size() < 63) a += ch;
        if (in.backspace && !a.empty()) a.pop_back();
        if (in.cancel) { a = edit_before; edit_on = false; return Request::None; }
        bool done = in.mouse_click;
        for (Nav n : in.nav) done |= n == Nav::Accept;
        if (done) edit_on = false;
        return Request::None;
    }

    Request r = Request::None;
    // the tabs over a page: clicked, or L1 / R1
    if (in.mouse_click)
        for (const Hit& h : tab_hits)
            if (in.mouse_x >= h.x && in.mouse_x < h.x + h.w && in.mouse_y >= h.y && in.mouse_y < h.y + h.h) {
                std::vector<Screen> v = pages();
                if (h.index == -1) step_page(-1);
                else if (h.index == -2) step_page(1);
                else if (h.index < int(v.size()) && v[size_t(h.index)] != screen) go(v[size_t(h.index)], false);
                return Request::None;
            }
    for (Nav n : in.nav)
        if (n == Nav::PrevPage || n == Nav::NextPage) { step_page(n == Nav::PrevPage ? -1 : 1); return Request::None; }
    const auto& it = items();
    // the mouse picks what it is over
    int over = -1;
    for (const Hit& h : hits)
        if (in.mouse_x >= h.x && in.mouse_x < h.x + h.w && in.mouse_y >= h.y && in.mouse_y < h.y + h.h) over = h.index;
    if (in.mouse_moved && over >= 0 && selectable(it[size_t(over)].kind)) sel = over;
    if (in.mouse_click && over >= 0 && selectable(it[size_t(over)].kind)) {
        sel = over;
        return activate(it[size_t(over)], 0, in.mouse_x);
    }
    for (Nav n : in.nav) {
        const auto& cur = items();
        if (sel >= int(cur.size())) sel = first_selectable(0, 1);
        const Item& item = cur[size_t(sel)];
        switch (n) {
        case Nav::Up: sel = first_selectable(sel - 1, -1); break;
        case Nav::Down: sel = first_selectable(sel + 1, 1); break;
        case Nav::Left: case Nav::Right: {
            int dir = n == Nav::Left ? -1 : 1;
            if (item.kind == TOGGLE) {
                if ((dir > 0) != toggle_value(item)) r = activate(item, dir);
            } else if (item.kind == SLIDER || item.kind == CHOICE) {
                r = activate(item, dir);
            }
            break;
        }
        case Nav::Accept:
            if (item.kind != SLIDER) r = activate(item, item.id == GAME || item.press ? 0 : 1);   // (Play: plays)
            break;
        case Nav::Back: back(); break;
        default: break;
        }
        if (r != Request::None || out_t >= 0) break;
    }
    if (r == Request::None && pending != Request::None) { r = pending; pending = Request::None; }
    return r;
}

void FrontEnd::show_page(int p) {
    if (screen != MAIN) show_main();
    // its parents first (the stack Back walks)
    std::vector<Screen> chain;
    for (Screen s = Screen(GAME_PAGE + p); is_page(s) && chain.size() < 8; ) {
        chain.insert(chain.begin(), s);
        const int parent = game_page(s).parent;
        if (parent < 0) break;
        s = Screen(GAME_PAGE + parent);
    }
    for (Screen s : chain) go(s);
    rebuild_live();
    sel = first_selectable(0, 1);
}

void FrontEnd::fade_out(Request r) {
    if (is_page(screen) && out_t < 0) start_out(r, OUT_PLAY, true);
}

void FrontEnd::rebuild_live() {
    // keep the selection on the same row as rows come and go
    Id sel_id = NONE;
    int sel_action = -1, sel_game = -1;
    if (sel >= 0 && sel < int(live_items.size())) { sel_id = live_items[size_t(sel)].id; sel_action = live_items[size_t(sel)].action; sel_game = live_items[size_t(sel)].game_id; }
    std::vector<Item>& v = live_items;
    v.clear();
    if (is_page(screen)) {   // the game's page: its rows (Back: the core's)
        std::vector<GameRow> g;
        if (rows) rows->page_rows(int(screen) - GAME_PAGE, g);
        for (const GameRow& r : g) {
            if (r.id < 0) v.push_back({r.label, r.hint, BUTTON, BACK});
            else v.push_back({r.label, r.hint, r.kind, GAME_OWN, r.action, r.id, r.lit, r.press});
        }
    } else if (screen == PREPARE) {
        v.push_back({std::string("Made from your ROMs once, on this ") + DEVICE + "; then kept.", "", NOTE, NONE});
        v.push_back({"", "", SECTION, NONE});
        for (const PrepareView::Row& r : prep.rows) v.push_back({r.name, r.state, STATUS, NONE, r.done ? 1 : 0});
        v.push_back({"", "", SECTION, NONE});
        v.push_back({prep.done ? "All made." : "All of it: " + std::to_string(int(prep.progress * 100.0f + 0.5f)) + "%", "", NOTE, NONE});
        v.push_back({"Continue in the background", "Go on to the game now: these are finished meanwhile (the game runs slower until then; what is not made yet is waited for or left out).", BUTTON, PREPARE_CONTINUE});
    } else if (screen == ROMS) {
        // one screen, no scrolling: the zips to look for by name, what is done
        v.push_back({std::string(roms_first ? "No game is set up yet: give" : "Give") + " the program your arcade zips (MAME's sets); each game is made from them once, on this " + DEVICE + ".", "", NOTE, NONE});
        v.push_back({"The zips to find", "", SECTION, NONE});
        for (const RomsView::Game& g : roms.games) v.push_back({g.title, g.state, STATUS, NONE, g.ready ? 1 : 0});
        if (!roms.status.empty()) v.push_back({roms.status, "", NOTE, NONE});
        if (!roms.making.empty())   // found and made: now the menus, from the game's own font (then PREPARE)
            v.push_back({"Found: making the menus from " + roms.making + "\u2026", std::to_string(int(roms.making_progress * 100.0f + 0.5f)) + "%", STATUS, NONE});
        const std::string wait = roms.busy ? " (when this one is done)" : "";
#ifdef __ANDROID__
        v.push_back({"Choose zips…", "Pick the zips in the phone's files (several at once; Downloads, a USB stick, a cloud drive): " + program.zips + ". They are copied in, then removed once made." + wait, BUTTON, ROMS_CHOOSE});
        v.push_back({"Look in " + roms.folder + "/ again", "The app's own folder Android/data/" + program.app_id + "/files/" + roms.folder + "/ (from a computer by USB) is looked in at the start: put the zips there, then this." + wait, BUTTON, ROMS_LOOK});
#else
        v.push_back({"Choose zips…", "Pick the zips (several at once, from any folder): " + program.zips + ". Or drop them on this window." + wait, BUTTON, ROMS_CHOOSE});
        v.push_back({"Look in " + roms.folder + "/ again", "The folder " + roms.folder + "/ next to the program is looked in at the start: put the zips there, then this. Then the folders below" + (program.zip_names.empty() ? std::string(".") : ", for zips named " + program.zip_names + ".") + wait, BUTTON, ROMS_LOOK});
        {   // the other folders looked in, on one line
            std::string also = "Also looked in: ";
            if (roms.elsewhere.empty()) also += "EmuDeck's, RetroDECK's or MAME's ROM folders (none here)";
            for (size_t i = 0; i < roms.elsewhere.size(); i++) also += (i ? ", " : "") + roms.elsewhere[i];
            v.push_back({also, "", NOTE, NONE});
        }
#endif
        v.push_back({roms_first ? "Quit" : "Back", "", BUTTON, roms_first ? QUIT : BACK});
    }
    for (size_t i = 0; i < v.size(); i++)
        if (v[i].id == sel_id && v[i].action == sel_action && v[i].game_id == sel_game && sel_id != NONE) sel = int(i);
    if (sel >= int(v.size()) || !selectable(v[size_t(sel)].kind)) sel = first_selectable(std::min(sel, int(v.size()) - 1), 1);
    item_anim.resize(v.size(), 0.0f);
    knob_anim.resize(v.size(), -1.0f);
}
AskText FrontEnd::ask_words() const {
    if (ask_quit) return {"Quit?", {}};
    if (ask_reset) return {"Reset settings?", {"Everything on the Settings page goes back to how it came.", "Your controls, game options, records and ROMs stay."}};
    return rows ? rows->ask_text(ask_choice) : AskText{};
}

// the pop-up: the title's Quit?, or the Courses one (Daytona USA 2 + Scud chosen, Scud Race's courses not
// made yet): OK makes them now (and Daytona's board, if Scud's was running)
Request FrontEnd::update_ask(const Input& in) {
    ask_t += frame_dt;
    auto choose = [&](int k) -> Request {
        ask_on = false;
        if (ask_quit) {
            ask_quit = false;
            if (k == 0) start_out(Request::Quit, OUT_QUIT, true);
            return Request::None;
        }
        if (ask_reset) {
            ask_reset = false;
            if (k != 0) return Request::None;
            settings->reset(!program.engine_help.empty(), program.engine_half, !program.voice_help.empty());
            if (rows) rows->reset_settings();
            return Request::SettingsChanged;
        }
        if (k != 0) return Request::None;   // Cancel: the Game stays as it was
        const Request r = rows ? rows->ask_accept(ask_choice) : Request::None;
        if (game != ask_choice.set) { game = ask_choice.set; settings->game_set = game; }
        return r;
    };
    for (const Hit& h : ask_hits) {
        const bool over = in.mouse_x >= h.x && in.mouse_x < h.x + h.w && in.mouse_y >= h.y && in.mouse_y < h.y + h.h;
        if (over && in.mouse_moved) ask_sel = h.index;
        if (over && in.mouse_click) return choose(h.index);
    }
    for (Nav n : in.nav) {
        switch (n) {
        case Nav::Left: case Nav::Up: ask_sel = 0; break;
        case Nav::Right: case Nav::Down: ask_sel = 1; break;
        case Nav::Accept: return choose(ask_sel);
        case Nav::Back: return choose(1);
        default: break;
        }
    }
    return Request::None;
}

void FrontEnd::draw_ask(Canvas& c) {
    if (arcade_menu(c) || (screen == TITLE && game_look(c))) { draw_game_ask(c); return; }
    const float s = c.s(), a = ease_out(ask_t / 0.25f);
    c.rect(0, 0, c.W(), c.H(), Color(0.0f, 0.0f, 0.02f, 0.6f * a));
    const AskText at = ask_words();
    const float w = std::min(1000 * s, c.W() - 80 * s), h = (at.lines.empty() ? 260 : 400) * s;
    const float x = (c.W() - w) * 0.5f, y = (c.H() - h) * 0.5f + (1 - a) * 20 * s;
    c.shadow(x, y + 14 * s, w, h, 26 * s, 46 * s, Color(0, 0, 0, 0.5f * a));
    c.rect(x, y, w, h, Color::hex(0x0B1222, 0.96f * a), 26 * s);
    c.rect(x, y, w, h, Color(1, 1, 1, 0.1f * a), 26 * s, 1.2f * s);
    c.text(HEADING, x + 48 * s, y + 40 * s, at.heading, INK.alpha(a));
    const std::vector<std::string>& lines = at.lines;
    float ty = y + 40 * s + c.line_h(HEADING) + 24 * s;
    for (const std::string& l : lines) { c.text(BODY, x + 48 * s, ty, l, INK.alpha(0.8f * a)); ty += c.line_h(BODY) + 6 * s; }
    ask_hits.clear();
    const float bw = 220 * s, bh = 64 * s, by = y + h - bh - 36 * s;
    const char* labels[2] = {"OK", "Cancel"};
    for (int k = 0; k < 2; k++) {
        const float bx = x + w - 48 * s - (2 - k) * bw - (1 - k) * 24 * s;
        const bool on = ask_sel == k;
        c.rect(bx, by, bw, bh, on ? ACCENT.alpha(a) : Color(1, 1, 1, 0.08f * a), 16 * s);
        c.text(BODY, bx + bw * 0.5f, by + (bh - c.line_h(BODY)) * 0.5f, labels[k], on ? Color::hex(0x0B1222, a) : INK.alpha(0.85f * a), CENTER);
        ask_hits.push_back(Hit{bx, by, bw, bh, k});
    }
}

float FrontEnd::music_level() const {
    float k = music_fade;
    if (out_t >= 0 && out_music) k *= std::max(0.0f, 1.0f - out_t / OUT_PLAY);
    return k * k;
}

float FrontEnd::content_x(const Canvas& c) const {
    float safe = std::min(c.W(), c.H() * 16.0f / 9.0f);
    return (c.W() - safe) * 0.5f + 128.0f * c.s();
}

// ---- drawing

void FrontEnd::draw_left_shade(Canvas& c, float x0, float strength) {
    float s = c.s();
    Color d = Color::hex(0x050912);
    c.rect_h(0, 0, x0 + 520 * s, c.H(), d.alpha(0.82f * strength), d.alpha(0.55f * strength));
    c.rect_h(x0 + 520 * s, 0, 640 * s, c.H(), d.alpha(0.55f * strength), d.alpha(0.0f));
    c.rect_v(0, c.H() - 190 * s, c.W(), 190 * s, d.alpha(0.0f), d.alpha(0.55f * strength));
}

void FrontEnd::draw_logo(Canvas& c, float x, float y, float w, float alpha) {
    float s = c.s();
    if (c.logo_ok()) {
        float h = w * float(c.logo.h) / float(c.logo.w);
        c.image(c.logo, x + 3 * s, y + 9 * s, w, h, Color(0.02f, 0.04f, 0.10f, 0.35f * alpha));
        c.image(c.logo, x, y, w, h, Color(1, 1, 1, alpha));
    } else { // no logo extracted: the name in type
        float k = w / (560 * s);
        const GameNames nm = rows ? rows->names(game) : GameNames{game, "", ""};
        c.text(ui::TITLE, x, y, nm.name, INK.alpha(alpha));
        c.text(HEADING, x + 4 * s * k, y + c.line_h(ui::TITLE), nm.sub, ACCENT.alpha(alpha), LEFT, 3);
    }
}

void FrontEnd::draw_list(Canvas& c, float x0, float y0, float alpha) {
    float s = c.s(), dt = frame_dt;
    const auto& it = items();
    float item_h = 70 * s, pill_w = 470 * s, pill_h = 58 * s;
    hits.clear();
    play_arrows_w = 0;
    float sel_y = y0 + float(sel) * item_h;
    if (hl_y < 0) hl_y = sel_y;
    hl_y = approach(hl_y, sel_y, 22.0f, dt);
    // the highlight: a soft pill with an accent mark
    c.rect_h(x0 - 30 * s, hl_y, pill_w, pill_h, Color(0.05f, 0.08f, 0.16f, 0.55f * alpha), Color(0.05f, 0.08f, 0.16f, 0.10f * alpha), pill_h / 2);
    c.rect_h(x0 - 30 * s, hl_y, pill_w, pill_h, Color(1, 1, 1, 0.16f * alpha), Color(1, 1, 1, 0.03f * alpha), pill_h / 2);
    c.rect(x0 - 30 * s, hl_y, pill_w, pill_h, Color(1, 1, 1, 0.14f * alpha), pill_h / 2, 1.2f * s);
    c.rect(x0 - 12 * s, hl_y + pill_h * 0.5f - 13 * s, 5 * s, 26 * s, ACCENT.alpha(alpha), 2.5f * s);
    for (size_t i = 0; i < it.size(); i++) {
        float y = y0 + float(i) * item_h;
        float& a = item_anim[i];
        a = approach(a, int(i) == sel ? 1.0f : 0.0f, 14.0f, dt);
        float ty = y + (pill_h - c.line_h(ITEM)) * 0.5f - 1 * s;
        Color col = Color(INK.r, INK.g, INK.b, (0.62f + 0.38f * a) * alpha);
        c.text(ITEM, x0 + 14 * s + a * 10 * s + 1.5f * s, ty + 2.5f * s, it[i].label, Color(0.01f, 0.02f, 0.06f, 0.45f * alpha));
        c.text(ITEM, x0 + 14 * s + a * 10 * s, ty, it[i].label, col);
        if (it[i].kind == CHOICE) {   // the main menu's Game: its value at the pill's right, arrows when selected
            float vy = y + (pill_h - c.line_h(BODY)) * 0.5f;
            std::string v = value_text(it[i]);
            if (int(i) == sel) v = "\u2039  " + v + "  \u203A";
            const float vr = x0 - 30 * s + pill_w - 22 * s;
            c.text(BODY, vr, vy, v, ACCENT.alpha((0.7f + 0.3f * a) * alpha), RIGHT);
            if (it[i].id == GAME && int(i) == sel) { play_arrows_w = c.measure(BODY, v); play_arrows_x = vr - play_arrows_w; }
        }
        hits.push_back(Hit{x0 - 30 * s, y, pill_w, item_h - 4 * s, int(i)});
    }
    // what the selected item does
    if (sel < int(it.size()) && !it[size_t(sel)].hint.empty()) {
        float hy = y0 + float(it.size()) * item_h + 26 * s;
        c.text(BODY, x0 - 10 * s + 1.2f * s, hy + 2 * s, it[size_t(sel)].hint, Color(0.01f, 0.02f, 0.06f, 0.5f * alpha));
        c.text(BODY, x0 - 10 * s, hy, it[size_t(sel)].hint, INK.alpha(0.72f * alpha));
    }
}

void FrontEnd::draw_panel_rows(Canvas& c, float x, float y, float w, float alpha) {
    float s = c.s(), dt = frame_dt;
    const auto& it = items();
    bool binds = screen == CONTROLS;
    float row_h = (binds ? 56 : 64) * s, sec_h = (binds ? 48 : 54) * s;
    auto height = [&](const Item& i) { return i.kind == SECTION ? (i.label.empty() ? sec_h * 0.4f : sec_h) : row_h; };
    float content = 20 * s;
    for (const Item& i : it) content += height(i);
    content += 16 * s;
    // a long list scrolls inside a panel that fits the window
    float view = std::min(content, c.H() - y - 150 * s);
    float sel_top = 20 * s, sel_hh = row_h;
    for (size_t i = 0; i < it.size(); i++) {
        if (int(i) == sel) { sel_hh = height(it[i]); break; }
        sel_top += height(it[i]);
    }
    if (content > view) {
        float margin = row_h * 1.5f;
        if (sel_top - scroll_target < margin) scroll_target = sel_top - margin;
        if (sel_top + sel_hh - scroll_target > view - margin) scroll_target = sel_top + sel_hh - view + margin;
        scroll_target = std::clamp(scroll_target, 0.0f, content - view);
    } else {
        scroll_target = 0;
    }
    scroll = approach(scroll, scroll_target, 18.0f, dt);
    float total = view;
    c.shadow(x, y + 14 * s, w, total, 26 * s, 46 * s, Color(0, 0, 0, 0.45f * alpha));
    c.rect(x, y, w, total, PANEL.alpha(alpha), 26 * s);
    c.rect(x, y, w, total, Color(1, 1, 1, 0.08f * alpha), 26 * s, 1.2f * s);
    hits.clear();
    // rows show inside the panel, fading out at its edges
    float top = y + 6 * s, bottom = y + total - 6 * s;
    auto vis = [&](float ry, float rh) {
        float inside = std::min(ry + rh - top, bottom - ry) / rh; // 1: wholly inside
        return std::clamp((inside - 0.6f) / 0.4f, 0.0f, 1.0f);
    };
    float sel_y = y + sel_top - scroll;
    if (hl_y < 0) hl_y = sel_y;
    hl_y = approach(hl_y, sel_y, 22.0f, dt);
    float hv = vis(hl_y, row_h) * alpha;
    if (hv > 0) {
        c.rect_h(x + 14 * s, hl_y + 4 * s, w - 28 * s, row_h - 8 * s, Color(1, 1, 1, 0.13f * hv), Color(1, 1, 1, 0.05f * hv), 16 * s);
        c.rect(x + 22 * s, hl_y + row_h * 0.5f - 12 * s, 4.5f * s, 24 * s, ACCENT.alpha(hv), 2.25f * s);
    }

    float yy = y + 20 * s - scroll;
    float right = x + w - 40 * s;
    float wid = 290 * s;
    float key_x = right - 470 * s, pad_x = right - 230 * s; // the Controls screen's two columns
    if (binds) {
        float hy = y - c.line_h(CAPTION) - 12 * s;
        c.text(CAPTION, key_x, hy, "KEYBOARD", ACCENT.alpha(0.9f * alpha), LEFT, 3.5f);
        c.text(CAPTION, pad_x, hy, "PAD OR WHEEL", ACCENT.alpha(0.9f * alpha), LEFT, 3.5f);
    }
    for (size_t i = 0; i < it.size(); i++) {
        const Item& item = it[i];
        float h = height(item);
        float va = vis(yy, h) * alpha;
        if (item.kind == SECTION) {
            if (va > 0 && !item.label.empty()) {
                std::string up;
                for (char ch : item.label) up += char(toupper(ch));
                c.text(CAPTION, x + 40 * s, yy + sec_h - c.line_h(CAPTION) - 10 * s, up, ACCENT.alpha(0.9f * va), LEFT, 3.5f);
            }
            yy += h;
            continue;
        }
        float& a = item_anim[i];
        a = approach(a, int(i) == sel ? 1.0f : 0.0f, 14.0f, dt);
        if (va <= 0) { yy += h; continue; }
        float cy = yy + row_h * 0.5f;
        if (item.kind == STATUS) {   // a game and its state (ready: the accent)
            c.text(BODY, x + 40 * s, cy - c.line_h(BODY) * 0.5f, item.label, INK.alpha(0.9f * va));
            c.text(SMALL, right, cy - c.line_h(SMALL) * 0.5f, item.hint, (item.action ? ACCENT : INK).alpha((item.action ? 1.0f : 0.6f) * va), RIGHT);
            yy += h;
            continue;
        }
        if (item.kind == NOTE) {
            c.text(SMALL, x + 40 * s, cy - c.line_h(SMALL) * 0.5f, item.label, (item.lit ? ACCENT : INK).alpha(0.8f * va));
            yy += h;
            continue;
        }
        Color lab = INK.alpha((0.66f + 0.34f * a) * va);
        c.text(BODY, x + 40 * s + a * 6 * s, cy - c.line_h(BODY) * 0.5f, item.label, lab);
        float& k = knob_anim[i];
        switch (item.kind) {
        case TOGGLE: {
            bool on = toggle_value(item);
            if (k < 0) k = on ? 1.0f : 0.0f;
            k = approach(k, on ? 1.0f : 0.0f, 16.0f, dt);
            float tw = 62 * s, th = 34 * s, tx = right - tw, ty = cy - th / 2;
            Color off = Color(1, 1, 1, 0.16f);
            Color mix = Color(off.r + (ACCENT.r - off.r) * k, off.g + (ACCENT.g - off.g) * k, off.b + (ACCENT.b - off.b) * k, (0.16f + 0.84f * k) * va);
            c.rect(tx, ty, tw, th, mix, th / 2);
            float kx = tx + th / 2 + k * (tw - th);
            c.shadow(kx - 12 * s, cy - 12 * s + 2 * s, 24 * s, 24 * s, 12 * s, 4 * s, Color(0, 0, 0, 0.35f * va));
            c.circle(kx, cy, 12.5f * s, Color(1, 1, 1, va));
            c.text(SMALL, tx - 16 * s, cy - c.line_h(SMALL) * 0.5f, on ? "On" : "Off", INK.alpha(0.55f * va), RIGHT);
            break;
        }
        case SLIDER: {
            int v = item.id == MUSIC_VOLUME ? settings->music_volume : item.id == SFX_VOLUME ? settings->sfx_volume : item.id == VOICE_VOLUME ? std::max(settings->voice_volume, 0) : item.id == ENGINE_VOLUME ? std::max(settings->engine_volume, 0) : settings->volume;
            float target = float(v) / float(slider_max(item.id));
            if (k < 0) k = target;
            k = approach(k, target, 18.0f, dt);
            float sw = wid - 70 * s, sx = right - sw;
            slider_x = sx; slider_w = sw;
            c.rect(sx, cy - 3 * s, sw, 6 * s, Color(1, 1, 1, 0.16f * va), 3 * s);
            c.rect_h(sx, cy - 3 * s, std::max(sw * k, 6 * s), 6 * s, ACCENT.alpha(0.75f * va), ACCENT.alpha(va), 3 * s);
            c.shadow(sx + sw * k - 11 * s, cy - 9 * s, 22 * s, 22 * s, 11 * s, 4 * s, Color(0, 0, 0, 0.35f * va));
            c.circle(sx + sw * k, cy, (10.0f + 2.0f * a) * s, Color(1, 1, 1, va));
            c.text(SMALL, sx - 22 * s, cy - c.line_h(SMALL) * 0.5f, value_text(item), INK.alpha(0.8f * va), RIGHT);
            break;
        }
        case CHOICE: {
            float cx0 = right - wid;
            choice_x = cx0; choice_w = wid;
            c.rect(cx0, cy - 20 * s, wid, 40 * s, Color(1, 1, 1, (0.05f + 0.05f * a) * va), 20 * s);
            c.text(HEADING, cx0 + 18 * s, cy - c.line_h(HEADING) * 0.5f - 2 * s, "‹", INK.alpha((0.35f + 0.5f * a) * va));
            c.text(HEADING, right - 18 * s, cy - c.line_h(HEADING) * 0.5f - 2 * s, "›", INK.alpha((0.35f + 0.5f * a) * va), RIGHT);
            c.text(BODY, cx0 + wid * 0.5f, cy - c.line_h(BODY) * 0.5f, value_text(item), INK.alpha(va), CENTER);
            break;
        }
        case BIND: {
            const Binding& b = settings->bind[item.action];
            if (capture == int(i)) {
                float pulse = 0.55f + 0.45f * std::sin(t_total * 5.0f);
                c.rect(key_x - 12 * s, cy - 21 * s, right - key_x + 24 * s, 42 * s, ACCENT.alpha(0.16f * va), 21 * s);
                c.rect(key_x - 12 * s, cy - 21 * s, right - key_x + 24 * s, 42 * s, ACCENT.alpha(0.7f * pulse * va), 21 * s, 1.5f * s);
                c.text(SMALL, key_x + 8 * s, cy - c.line_h(SMALL) * 0.5f, "Press a key or a gamepad button…", INK.alpha(va));
            } else {
                Color kc = INK.alpha((b.key.empty() ? 0.35f : 0.95f) * va);
                if (b.key.empty()) c.text(BODY, key_x, cy - c.line_h(BODY) * 0.5f, "—", kc);
                else c.keycap(key_x, cy - 17 * s, key_label(b.key), kc);
                Color pc = INK.alpha((b.pad.empty() ? 0.35f : 0.95f) * va);
                if (b.pad.empty()) c.text(BODY, pad_x, cy - c.line_h(BODY) * 0.5f, "—", pc);
                else c.keycap(pad_x, cy - 17 * s, pad_label(b.pad), pc);
            }
            break;
        }
        case EDIT: {
            float ew = 380 * s, ex = right - ew;
            std::string v = value_text(item);
            c.rect(ex, cy - 20 * s, ew, 40 * s, Color(1, 1, 1, (0.05f + 0.05f * a) * va), 20 * s);
            if (edit_on && int(i) == sel) {
                float pulse = 0.55f + 0.45f * std::sin(t_total * 5.0f);
                c.rect(ex, cy - 20 * s, ew, 40 * s, ACCENT.alpha(0.7f * pulse * va), 20 * s, 1.5f * s);
                if (std::fmod(t_total, 1.0f) < 0.6f) v += "|";
            }
            if (v.empty()) c.text(SMALL, ex + 20 * s, cy - c.line_h(SMALL) * 0.5f, "type it here", INK.alpha(0.35f * va));
            else c.text(BODY, ex + 20 * s, cy - c.line_h(BODY) * 0.5f, v, INK.alpha(va));
            break;
        }
        default: break;
        }
        if (va > 0.5f && selectable(item.kind)) hits.push_back(Hit{x + 14 * s, yy, w - 28 * s, row_h, int(i)});
        yy += h;
    }
    // where the list stands, when it scrolls
    if (content > view + 1) {
        float th = view * view / content, ty = y + (view - th) * (scroll / (content - view));
        c.rect(x + w - 12 * s, ty + 14 * s, 4 * s, th - 28 * s, Color(1, 1, 1, 0.22f * alpha), 2 * s);
    }
    if (sel < int(it.size()) && !it[size_t(sel)].hint.empty())
    {
        std::string h = it[size_t(sel)].hint;   // one line here: wrap's line breaks as spaces
        std::replace(h.begin(), h.end(), '\n', ' ');
        c.text(SMALL, x + 8 * s, y + total + 22 * s, h, INK.alpha(0.62f * alpha));
    }
}

namespace {
struct CreditLine { Style st; const char* text; bool accent; };
// the core's thanks, after the game's credits (ProgramText::credits)
const CreditLine CREDIT_LINES[] = {
    {CAPTION, "WITH THANKS", true},
    {SMALL, "MAME (BSD-3-Clause): the hardware reference. R. Belmont, Ville Linde, ElSemi, MetalliC and the MAME team.", false},
    {SMALL, "MIR by Vladimir Makarov (MIT): the compiler the recompiler uses  ·  Musashi 68000 core by Karl Stenerud (MIT).", false},
    {SMALL, "stb_truetype and stb_image by Sean Barrett  ·  Outfit typeface (SIL Open Font License 1.1).", false},
    {SMALL, "SDL3 (zlib licence)  ·  Vulkan headers by Khronos.", false},
};
// the game's credits (their texts held by `p`), then the core's thanks
std::vector<CreditLine> credit_lines(const ProgramText& p) {
    std::vector<CreditLine> out;
    for (const ProgramText::Credit& l : p.credits) out.push_back({l.heading ? CAPTION : l.st, l.text.c_str(), l.heading});
    for (const CreditLine& l : CREDIT_LINES) out.push_back(l);
    return out;
}
}

void FrontEnd::draw_credits(Canvas& c, float x, float y, float w, float alpha) {
    float s = c.s();
    float total = 40 * s;
    const std::vector<CreditLine> lines = credit_lines(program);
    for (const CreditLine& l : lines) total += l.st == CAPTION ? 52 * s : c.line_h(l.st) + 8 * s;
    total += 24 * s;
    c.shadow(x, y + 14 * s, w, total, 26 * s, 46 * s, Color(0, 0, 0, 0.45f * alpha));
    c.rect(x, y, w, total, PANEL.alpha(alpha), 26 * s);
    c.rect(x, y, w, total, Color(1, 1, 1, 0.08f * alpha), 26 * s, 1.2f * s);
    float yy = y + 22 * s;
    for (const CreditLine& l : CREDIT_LINES) {
        if (l.st == CAPTION) {
            yy += 22 * s;
            c.text(CAPTION, x + 40 * s, yy, l.text, ACCENT.alpha(0.9f * alpha), LEFT, 3.5f);
            yy += 30 * s;
        } else {
            c.text(l.st, x + 40 * s, yy, l.text, INK.alpha((l.st == BODY ? 0.92f : 0.7f) * alpha));
            yy += c.line_h(l.st) + 8 * s;
        }
    }
}

void FrontEnd::draw_tabs(Canvas& c, float x, float y, float alpha) {
    float s = c.s();
    std::vector<Screen> v = pages();
    tab_hits.clear();
    if (v.empty()) return;
    auto name = [this](Screen p) -> std::string {
        if (is_page(p)) return game_page(p).caps;
        switch (p) {
        case SETTINGS: return "SETTINGS";
        case ARCADE: return "GAME OPTIONS";
        case CONTROLS: return "CONTROLS";
        case ROMS: return "ROMS";
        default: return "CREDITS";
        }
    };
    float kh = 34 * s;
    auto cap = [&](const char* label, int index) {
        float w = c.keycap(x, y, label, INK.alpha(0.8f * alpha));
        tab_hits.push_back(Hit{x, y, w, kh, index});
        x += w + 22 * s;
    };
    cap(pad_hints ? "L1" : "Q", -1);
    for (size_t i = 0; i < v.size(); i++) {
        bool on = v[i] == screen;
        float w = c.measure(CAPTION, name(v[i]), 4);
        float ty = y + (kh - c.line_h(CAPTION)) * 0.5f;
        c.text(CAPTION, x, ty, name(v[i]), (on ? ACCENT : INK).alpha((on ? 1.0f : 0.5f) * alpha), LEFT, 4);
        if (on) c.rect(x, y + kh + 4 * s, w - 4 * s, 3 * s, ACCENT.alpha(alpha), 1.5f * s);
        tab_hits.push_back(Hit{x - 10 * s, y - 6 * s, w + 20 * s, kh + 12 * s, int(i)});
        x += w + 30 * s;
    }
    x += 8 * s - 30 * s + 22 * s;
    cap(pad_hints ? "R1" : "E", -2);
}

void FrontEnd::draw_hints(Canvas& c, float alpha) {
    float s = c.s();
    float y = c.H() - 64 * s;
    float x = c.W() - content_x(c) + 40 * s;
    // right-aligned: built from the right
    struct H { std::string key, what; };
    std::vector<H> hs;
    const auto& it = items();
    bool adjust = (screen == SETTINGS || screen == ARCADE) && sel < int(it.size()) && (it[size_t(sel)].kind == SLIDER || it[size_t(sel)].kind == CHOICE || it[size_t(sel)].kind == TOGGLE);
    bool only_back = screen == CREDITS;
    if (edit_on) {
        hs.push_back({"Esc", "Cancel"});
        hs.push_back({"Enter", "Done"});
    } else if (capture >= 0) {
        hs.push_back({"Del", "Unbind"});
        hs.push_back({pad_hints ? "Start" : "Esc", "Cancel"});
    } else if (only_back) {
        hs.push_back({pad_hints ? "B" : "Esc", "Back"});
    } else if (pad_hints) {
        if (screen != TITLE) hs.push_back({"B", "Back"});
        hs.push_back({"A", screen == TITLE ? "Start" : "Select"});
        if (adjust) hs.push_back({"←→", "Change"});
        hs.push_back({"↑↓", "Move"});
        if (!pages().empty()) hs.push_back({"L1 R1", "Page"});
    } else {
        if (screen != TITLE) hs.push_back({"Esc", "Back"});
        hs.push_back({"Enter", screen == TITLE ? "Start" : "Select"});
        if (adjust) hs.push_back({"←→", "Change"});
        hs.push_back({"↑↓", "Move"});
        if (!pages().empty()) hs.push_back({"Q E", "Page"});
    }
    if (screen == TITLE) hs = {};
    for (const H& h : hs) {
        float tw = c.measure(SMALL, h.what);
        x -= tw;
        c.text(SMALL, x, y + (34 * s - c.line_h(SMALL)) * 0.5f, h.what, INK.alpha(0.7f * alpha));
        float kw = std::max(34 * s, c.measure(KEY, h.key) + 22 * s);
        x -= kw + 10 * s;
        c.keycap(x, y, h.key, INK.alpha(0.9f * alpha));
        x -= 30 * s;
    }
    c.text(CAPTION, content_x(c) - 10 * s, y + (34 * s - c.line_h(CAPTION)) * 0.5f,
           program.name + (program.caption.empty() ? "" : "  ·  " + program.caption), INK.alpha(0.45f * alpha));
}

// ---- the arcade look (local/plans/INGAME_MENU_PLAN.md): the game's 8x16
// font, its amber; the chosen row a red bar. The pause menu and the pages
// opened from it (Settings, Game options, Controls) in a panel beside it.

namespace {
const Color AMBER = Color::hex(0xF0C000), WHITE = Color::hex(0xFFFFFF), GREY = Color::hex(0x8C8C8C),
            DIM = Color::hex(0x3A3A3A);
// the chosen row's bar and the band's line: the menu colour (settings: 0
// yellow, 1 blue, 2 red, the game's own), set as each frame is drawn
const uint32_t BARS[3] = {0x8A6A00, 0x0C3C96, 0x960C0C}, LINES[3] = {0xF0C000, 0x1070F0, 0xE01010};
Color RED_BAR = Color::hex(BARS[2]), RED_LINE = Color::hex(LINES[2]);
// the game's own menu colours (ArcadeLook menu_*), set as each frame is drawn: null none
const ArcadeLook* own_look = nullptr;
bool own_colours() { return own_look && own_look->menu_edge; }
Color edge_colour() { return own_colours() ? Color::hex(own_look->menu_edge) : AMBER; }
// the chosen row's bar
void sel_bar(Canvas& c, float x, float y, float w, float h, float a) {
    if (own_colours()) c.rect_h(x, y, w, h, Color::hex(own_look->menu_bar_l, a), Color::hex(own_look->menu_bar_r, a * 0.5f));
    else c.rect(x, y, w, h, RED_BAR.alpha(a));
}
std::string upper(const std::string& s) {
    std::string o = s;
    for (char& ch : o)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);
    return o;
}
// at most n characters (code points) of s
std::string fit(const std::string& s, int n) {
    if (n <= 0) return {};
    size_t i = 0;
    int k = 0;
    while (i < s.size() && k < n) {
        unsigned char ch = (unsigned char)s[i];
        i += ch < 0x80 ? 1 : ch >= 0xf0 ? 4 : ch >= 0xe0 ? 3 : 2;
        k++;
    }
    return s.substr(0, i);
}
int chars(const std::string& s) {
    int n = 0;
    for (unsigned char ch : s) n += (ch & 0xc0) != 0x80;
    return n;
}
// the panels: dark, see-through, an amber line top and bottom
// a panel's black: deeper over a paused race, whose HUD (tile layers: AUTO
// DRIVE, ROLLING START!!) would read through the rows at 0.72
static float panel_black = 0.72f;
void game_panel(Canvas& c, float x, float y, float w, float h, float alpha) {
    const float k = float(std::max(2, int(std::lround(4 * c.s()))));
    c.rect(x, y, w, h, Color(0, 0, 0, panel_black * alpha));
    c.rect(x, y, w, k, edge_colour().alpha(alpha));
    c.rect(x, y + h - k, w, k, edge_colour().alpha(alpha));
}
// words wrapped to n characters a line
std::vector<std::string> wrap(const std::string& s, int n) {
    std::vector<std::string> out;
    std::string line, word;
    auto flush_word = [&]() {
        if (word.empty()) return;
        if (!line.empty() && chars(line) + 1 + chars(word) > n) { out.push_back(line); line.clear(); }
        line += (line.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char ch : s) {
        if (ch == ' ') flush_word();
        else if (ch == '\n') { flush_word(); out.push_back(line); line.clear(); }
        else word += ch;
    }
    flush_word();
    if (!line.empty()) out.push_back(line);
    return out;
}

// the game font's text cut, wrapped and measured: by its characters (8x16
// fonts, as before) or, a font with letters of their own widths, by width (n
// characters of the font's mean width)
std::string fit_g(const Canvas& c, int mult, const std::string& s, int n) {
    return c.game_proportional() ? c.game_fit(mult, s, float(std::max(0, n)) * c.game_cw(mult)) : fit(s, n);
}
std::vector<std::string> wrap_g(const Canvas& c, int mult, const std::string& s, int n) {
    return c.game_proportional() ? c.game_wrap(mult, s, float(std::max(1, n)) * c.game_cw(mult)) : wrap(s, n);
}
float width_g(const Canvas& c, int mult, const std::string& s) {
    return c.game_proportional() ? c.game_measure(mult, s) : float(chars(s)) * c.game_cw(mult);
}
}

// the arcade look: the game's font is made, or the game has one still to be
// made (Outfit in its place until then, the layout the same). Only a game with
// no font of its own (or none chosen) has the plain menus.
bool FrontEnd::game_look(const Canvas& c) const { return c.game_font_ok() || has_game_font(game); }

bool FrontEnd::arcade_menu(const Canvas& c) const {
    if (alone_page()) return true;
    if (!game_look(c)) return false;
    if (screen == PAUSE || screen == MAIN) return true;
    if (stack.empty() || (stack[0] != PAUSE && stack[0] != MAIN)) return false;
    if (stack.size() == 1 && (screen == SETTINGS || screen == ARCADE || screen == CONTROLS)) return true;
    // a game page opened from a row in Settings (the main menu's or the pause menu's)
    if (is_page(screen) && stack.size() == 2 && stack[1] == SETTINGS) return true;
    // the main menu's Link play, ROMs, Credits; the lobby opened from Link play
    if (stack[0] != MAIN) return false;
    if (stack.size() == 1 && (screen == ROMS || screen == CREDITS)) return true;
    // a game page opened from the main menu, or from its pages
    if (!is_page(screen)) return false;
    for (size_t i = 1; i < stack.size(); i++) if (!is_page(stack[i])) return false;
    return true;
}

// the credits in the game's font: the hints' size, wrapped, the headings amber with a line
void FrontEnd::draw_game_credits(Canvas& c, float x, float y, float w, float h, float alpha) {
    const float s = c.s();
    const float cw = c.game_cw(GAME_HINT), hh = c.game_line_h(GAME_HINT), rule = c.game_rule(GAME_HINT), lh = std::round(hh * 1.3f);
    const int room = int((w - 6 * cw) / cw);
    float yy = y + std::round(16 * s);
    const float end = y + h - std::round(8 * s);   // whole lines inside the panel only
    for (const CreditLine& l : credit_lines(program)) {
        if (l.st == CAPTION) {
            yy += std::round(lh * 0.5f);
            if (yy + lh > end) return;
            const float tw = c.game_text(GAME_HINT, x + 3 * cw, yy, l.text, AMBER.alpha(alpha));
            c.rect(x + 3 * cw + tw + cw, std::round(yy + hh * 0.5f), w - 6 * cw - tw - cw, rule, edge_colour().alpha(0.45f * alpha));
            yy += lh;
            continue;
        }
        for (const std::string& line : wrap_g(c, GAME_HINT, l.text, room)) {
            if (yy + lh > end) return;
            c.game_text(GAME_HINT, x + 3 * cw, yy, line, (l.st == BODY ? WHITE : Color(0.8f, 0.8f, 0.8f)).alpha(alpha));
            yy += lh;
        }
    }
}

// the rows of a page in the game's font; `live`: the screen's own (scrolls,
// mouse targets), else a still preview of the page the pause menu's row opens
void FrontEnd::draw_game_rows(Canvas& c, const std::vector<Item>& it, int cur, float x, float y, float w, float h, float alpha, bool live) {
    const float s = c.s(), dt = frame_dt;
    const float cw = c.game_cw(GAME_ROW), gh = c.game_line_h(GAME_ROW);
    const float hw = c.game_cw(GAME_HINT), hh = c.game_line_h(GAME_HINT), rule = c.game_rule(GAME_HINT);
    float row_h = std::round(gh * 1.4f), sec_h = std::round(hh * 1.7f);
    const bool binds = &it == &items_for(CONTROLS);
    // a note: its words wrapped at the hints' size, as many lines as it needs
    const int note_room = std::max(8, int((w - 5 * cw) / hw));
    const float note_lh = std::round(hh * 1.3f);
    auto height = [&](const Item& i) {
        if (i.kind == NOTE) return std::max(std::round(row_h * 0.8f), float(wrap_g(c, GAME_HINT, i.label, note_room).size()) * note_lh + std::round(12 * s));
        return i.kind == SECTION ? (i.label.empty() ? sec_h * 0.5f : sec_h) : row_h;
    };
    const float pad = std::round(16 * s);
    float content = pad * 2;
    for (const Item& i : it) content += height(i);
    bool dense = false;   // every label at the hints' size, for a list that must not scroll
    const float view = h - (binds ? std::round(hh * 1.5f) : 0.0f);
    if (content > view && alone_page()) {
        // ROMs and PREPARE alone: the rows closer together so all of it shows (no scrolling)
        int n = 0, ns = 0;
        for (const Item& i : it) { n += i.kind != NOTE && i.kind != SECTION; ns += i.kind == SECTION; }
        const float less = (content - view) / float(std::max(1, n) + ns * 0.5f);
        row_h = std::max(std::round(gh * 0.95f), std::round(row_h - less));
        sec_h = std::max(std::round(hh * 1.2f), std::round(sec_h - less * 0.5f));
        content = pad * 2;
        for (const Item& i : it) content += height(i);
        if (content > view && c.game_font_ok()) {   // still too long (PREPARE with every job): the hints' size, as close as it takes
            dense = true;
            const float most = std::round(hh * 1.4f), least = std::round(hh * 1.05f);
            for (row_h = most; ; row_h--) {
                content = pad * 2;
                for (const Item& i : it) content += height(i);
                if (content <= view || row_h <= least) break;
            }
        }
    }
    float sel_top = pad, sel_hh = row_h;
    for (size_t i = 0; i < it.size(); i++) {
        if (int(i) == cur) { sel_hh = height(it[i]); break; }
        sel_top += height(it[i]);
    }
    float off = 0;
    if (live) {
        if (content > view) {
            const float margin = row_h * 1.5f;
            if (sel_top - scroll_target < margin) scroll_target = sel_top - margin;
            if (sel_top + sel_hh - scroll_target > view - margin) scroll_target = sel_top + sel_hh - view + margin;
            scroll_target = std::clamp(scroll_target, 0.0f, content - view);
        } else {
            scroll_target = 0;
        }
        scroll = approach(scroll, scroll_target, 18.0f, dt);
        off = std::round(scroll);
        hits.clear();
    }
    // the rows inside the panel only: cut at its edges (Canvas::clip_y), so
    // a scrolling list's rows slide in and out there
    const float top = y + pad * 0.5f + (binds ? std::round(hh * 1.5f) : 0.0f), bottom = y + h - pad * 0.5f;
    const float right = x + w - 2 * cw, lx = x + 3 * cw;
    // the values' column: 14 characters from the right (◀, 10, ▶ and spaces)
    const float vcol = right - 14 * cw;
    // every label at the hints' size: the columns further right (the game's font only: Outfit, standing in, is too small so)
    const bool small = dense || (own_look && own_look->menu_labels_small && c.game_font_ok());
    const float key_x = x + w * (small ? 0.54f : 0.48f), pad_x = x + w * (small ? 0.73f : 0.74f);
    float head = 0;   // Controls: the two columns' names, kept at the panel's top
    if (binds) {
        head = std::round(hh * 1.5f);
        c.game_text(GAME_HINT, key_x, y + pad, "KEYBOARD", AMBER.alpha(alpha));
        c.game_text(GAME_HINT, pad_x, y + pad, driving_actions() || actions().wheel() ? "PAD OR WHEEL" : "PAD", AMBER.alpha(alpha));
    }
    float yy = y + pad + head - off;
    c.clip_y(top, bottom);
    for (size_t i = 0; i < it.size(); i++) {
        const Item& item = it[i];
        const float rh = height(item);
        const bool inside = yy + rh > top && yy < bottom;
        if (!inside) { yy += rh; continue; }
        if (item.kind == SECTION) {
            if (!item.label.empty()) {
                const float ty = yy + rh - hh - 4 * s;
                const float tw = c.game_text(GAME_HINT, lx - cw, ty, upper(item.label), AMBER.alpha(alpha));
                const float ly = std::round(ty + hh * 0.5f);
                c.rect(lx - cw + tw + hw, ly, right - (lx - cw + tw + hw), rule, edge_colour().alpha(0.45f * alpha));
            }
            yy += rh;
            continue;
        }
        if (item.kind == NOTE) {   // Link play's first note (what goes on) amber, the rest grey
            float ny = yy + std::round((rh - float(wrap_g(c, GAME_HINT, item.label, note_room).size()) * note_lh) * 0.5f);
            const Color nc = (item.lit ? AMBER : GREY).alpha(alpha);
            for (const std::string& line : wrap_g(c, GAME_HINT, item.label, note_room)) {
                c.game_text(GAME_HINT, lx - cw, ny, line, nc);
                ny += note_lh;
            }
            yy += rh;
            continue;
        }
        const bool on = int(i) == cur;
        const float ty = std::round(yy + (row_h - gh) * 0.5f);
        if (on) {
            sel_bar(c, x + 8 * s, yy + 2 * s, w - 16 * s, row_h - 4 * s, (live ? 0.92f : 0.5f) * alpha);
            c.game_text(dense ? GAME_HINT : GAME_ROW, lx - 2 * cw, dense ? std::round(yy + (row_h - hh) * 0.5f) : ty, "▶", WHITE.alpha(alpha));
        }
        const Color body = (on && live ? WHITE : AMBER).alpha(alpha);
        // the value's text and where it starts, so the label stops before it
        float vx = right;
        std::string val;
        switch (item.kind) {
        case TOGGLE: case CHOICE: {
            val = upper(value_text(item));
            if (item.kind == TOGGLE) val = toggle_value(item) ? "ON" : "OFF";
            vx = std::min(vcol, right - (width_g(c, GAME_ROW, val) + 4 * cw));
            break;
        }
        case SLIDER: vx = vcol; break;
        case BIND: vx = key_x + cw; break;
        case EDIT:   // typed text as typed (the font has lower case); room for 18 characters
            val = value_text(item);
            vx = right - 19 * cw;
            break;
        case STATUS:
            val = upper(item.hint);
            if (small) vx = std::max(lx + 12 * cw, right - width_g(c, GAME_HINT, val));   // at the labels' size: the row's name keeps the room
            else vx = std::max(lx + 12 * cw, right - std::max(float(chars(val)) * cw, c.game_measure(GAME_ROW, val)));   // (Outfit standing in: its own width)
            break;
        default: break;
        }
        // a label too long for its room: the hints' size (whole), cut only if that is too long too
        std::string lab = upper(item.label);
        // ... and where even that would be cut (a small window), a short value gives up the rest of its column
        if ((item.kind == TOGGLE || item.kind == CHOICE) && c.game_measure(GAME_HINT, lab) > float(int((vx - lx) / hw) - 1) * hw)
            vx = std::max(vx, std::min(right - (std::max(width_g(c, GAME_ROW, val), item.kind == TOGGLE ? width_g(c, GAME_ROW, "OFF") : 0.0f) + 4 * cw), lx + c.game_measure(GAME_HINT, lab) + 2 * hw));
        const int room = int((vx - lx) / cw) - 1;
        const Color lc = item.kind == NOTE ? GREY.alpha(alpha) : body;
        if (!small && (chars(lab) <= room || c.game_measure(GAME_ROW, lab) <= vx - lx - cw)) c.game_text(GAME_ROW, lx, ty, lab, lc);   // (Outfit, standing in: its own width)
        else {
            const int room2 = int((vx - lx) / hw) - 1;
            c.game_text(GAME_HINT, lx, std::round(yy + (row_h - hh) * 0.5f), fit_g(c, GAME_HINT, lab, room2), lc);
        }
        switch (item.kind) {
        case TOGGLE: case CHOICE: {
            const bool lit = item.kind == CHOICE || toggle_value(item);
            const float vw = std::max(width_g(c, GAME_ROW, val), item.kind == TOGGLE ? width_g(c, GAME_ROW, "OFF") : 0.0f);
            c.game_text(GAME_ROW, vx, ty, "◀", (on ? WHITE : GREY).alpha(alpha));
            c.game_text(GAME_ROW, vx + 2 * cw, ty, val, (lit ? body : GREY.alpha(alpha)));
            c.game_text(GAME_ROW, vx + vw + 3 * cw, ty, "▶", (on ? WHITE : GREY).alpha(alpha));
            if (live && on) { choice_x = vx; choice_w = vw + 4 * cw; }
            break;
        }
        case SLIDER: {
            const int v = item.id == MUSIC_VOLUME ? settings->music_volume : item.id == SFX_VOLUME ? settings->sfx_volume : item.id == VOICE_VOLUME ? std::max(settings->voice_volume, 0) : item.id == ENGINE_VOLUME ? std::max(settings->engine_volume, 0) : settings->volume;
            const int cells = (v * 10 + slider_max(item.id) / 2) / slider_max(item.id);
            c.game_text(GAME_ROW, vx, ty, "[", GREY.alpha(alpha));
            for (int n = 0; n < 10; n++) c.game_text(GAME_ROW, vx + float(n + 1) * cw, ty, "=", n < cells ? body : DIM.alpha(alpha));
            c.game_text(GAME_ROW, vx + 11 * cw, ty, "]", GREY.alpha(alpha));
            c.game_text(GAME_ROW, vx + 12 * cw + 0.5f * cw, ty, std::to_string(v), body);
            if (live && on) { slider_x = vx + cw; slider_w = 10 * cw; }
            break;
        }
        case BIND: {
            const Binding& b = settings->bind[item.action];
            const float hy2 = std::round(yy + (row_h - hh) * 0.5f);
            const int colw = int((pad_x - key_x) / hw) - 1, colw2 = int((x + w - pad_x) / hw) - 1;
            if (capture == int(i)) {
                if (std::fmod(t_total, 1.0f) < 0.6f) c.game_text(GAME_HINT, key_x, hy2, "PRESS A KEY OR BUTTON", WHITE.alpha(alpha));
            } else {
                c.game_text(GAME_HINT, key_x, hy2, b.key.empty() ? "-" : fit_g(c, GAME_HINT, upper(key_label(b.key)), colw), (b.key.empty() ? GREY.alpha(alpha) : body));
                c.game_text(GAME_HINT, pad_x, hy2, b.pad.empty() ? "-" : fit_g(c, GAME_HINT, upper(pad_label(b.pad)), colw2), (b.pad.empty() ? GREY.alpha(alpha) : body));
            }
            break;
        }
        case EDIT: {
            const bool typing = edit_on && on && live;
            c.rect(vx - cw * 0.5f, yy + 6 * s, 19 * cw, row_h - 12 * s, Color(0, 0, 0, 0.6f * alpha));
            c.rect(vx - cw * 0.5f, yy + row_h - 6 * s - rule, 19 * cw, rule, (typing ? WHITE : GREY).alpha(alpha));
            std::string v = val;
            if (chars(v) > 17) v = "..." + v.substr(v.size() - 14);
            if (v.empty() && !typing) c.game_text(GAME_HINT, vx, std::round(yy + (row_h - hh) * 0.5f), "TYPE IT HERE", GREY.alpha(alpha));
            else c.game_text(GAME_ROW, vx, ty, v + (typing && std::fmod(t_total, 1.0f) < 0.6f ? "_" : ""), body);
            break;
        }
        case STATUS:
            c.game_text(small ? GAME_HINT : GAME_ROW, vx, small ? std::round(yy + (row_h - hh) * 0.5f) : ty, val, (item.action ? AMBER : GREY).alpha(alpha));
            break;
        default: break;
        }
        if (live && selectable(item.kind)) {   // the mouse: the row's part that shows
            const float h0 = std::max(yy, top), h1 = std::min(yy + row_h, bottom);
            if (h1 > h0) hits.push_back(Hit{x, h0, w, h1 - h0, int(i)});
        }
        yy += rh;
    }
    c.clip_off();
    // where the list stands, when it scrolls
    if (content > view + 1) {
        const float th = view * view / content, sy = y + (view - th) * (off / (content - view));
        c.rect(x + w - 10 * s, sy + 10 * s, std::max(2.0f, 4 * s), th - 20 * s, edge_colour().alpha(0.5f * alpha));
    }
}

void FrontEnd::draw_arcade_menu(Canvas& c, float alpha, bool own_logo) {
    const float s = c.s(), W = c.W(), H = c.H();
    const float safe = std::min(W, H * 16.0f / 9.0f), sx0 = (W - safe) * 0.5f;
    const float enter = alpha;   // no fade on a new page: the menus stay put (only the title's way in fades)
    // PREPARE and the first start's ROMs: a page with no menu beside it
    const bool alone = alone_page();
    const Screen base = screen == PAUSE || screen == MAIN || alone || stack.empty() ? screen : stack[0];
    // the chequered band across, a red line under it, PAUSE / MAIN MENU over it
    const float sq = std::max(2.0f, std::round(24 * s)), band = std::round(148 * s);
    const bool own_band = own_look && own_look->band_draw;   // (drawn with the page's name, below)
    if (own_band) {
    } else if (own_look && !own_look->menu_band.empty()) {   // the game's band: flat stripes top to bottom, a black line under
        const std::vector<uint32_t>& b = own_look->menu_band;
        const float k = 2 * sq / float(b.size());
        for (size_t i = 0; i < b.size(); i++) {
            const float y0 = std::round(band + float(i) * k), y1 = std::round(band + float(i + 1) * k);
            c.rect(0, y0, W, y1 - y0, Color::hex(b[i], alpha));
        }
        c.rect(0, band + 2 * sq, W, std::max(2.0f, std::round(4 * s)), Color(0, 0, 0, alpha));
    } else {
        for (int row = 0; row < 2; row++)
            for (int n = 0; float(n) * sq < W; n++)
                c.rect(float(n) * sq, band + float(row) * sq, sq, sq, (n + row) % 2 == 0 ? Color(0.92f, 0.92f, 0.92f, alpha) : Color(0.06f, 0.06f, 0.07f, alpha));
        c.rect(0, band + 2 * sq, W, std::max(2.0f, std::round(5 * s)), RED_LINE.alpha(alpha));
    }
    {
        // a main menu's page: its name
        const std::string t = base == PAUSE ? "PAUSE" : screen == PREPARE ? "PREPARING" : screen == MAIN ? "MAIN MENU" : screen == SETTINGS ? "SETTINGS" : screen == ARCADE ? "GAME OPTIONS"
                            : screen == CONTROLS ? "CONTROLS" : is_page(screen) ? game_page(screen).caps : screen == ROMS ? "ROMS" : "CREDITS";
        const float tw = c.game_measure(GAME_BIG, t), th = c.game_line_h(GAME_BIG);
        const float ty = std::round(band + sq - th * 0.5f);
        // (a game's own band: a pill, its ends half circles)
        const float bh = th + 12 * s;
        const bool pill = own_look && !own_look->menu_band.empty();
        if (own_band) own_look->band_draw(c, band + sq, tw, t_total, alpha);
        else c.rect(W * 0.5f - tw * 0.5f - 24 * s - (pill ? bh * 0.25f : 0.0f), ty - 6 * s, tw + 48 * s + (pill ? bh * 0.5f : 0.0f), bh,
               Color(0, 0, 0, 0.85f * alpha), pill ? bh * 0.5f : 0.0f);
        c.game_text(GAME_BIG, W * 0.5f, ty, t, WHITE.alpha(alpha), CENTER);
        if (base == PAUSE && !pause_note.empty()) c.game_text(GAME_HINT, W * 0.5f, band + 2 * sq + 16 * s, pause_note, AMBER.alpha(alpha), CENTER);
    }
    if (own_logo && c.logo_ok()) draw_logo(c, ARCADE_LOGO_X(sx0, safe, s), 20 * s, ARCADE_LOGO_W * s, alpha);

    // the menu's rows (on a page: the row that opened it stays red, dimmer)
    const std::vector<Item>& prow = items_for(base);
    const bool on_page = screen != base || alone;
    int psel = sel;
    if (on_page) {
        for (size_t i = 0; i < prow.size(); i++)
            if (opens(prow[i], is_page(screen) && stack.size() > 1 && !is_page(stack[1]) ? stack[1] : screen)) psel = int(i);   // (opened from Settings: that row)
    }
    const float cw = c.game_cw(GAME_ROW), gh = c.game_line_h(GAME_ROW), hint_hw = c.game_cw(GAME_HINT);
    const float hint_line = std::round(c.game_line_h(GAME_HINT) * 1.3f);
    // the panels from under the band to the hint lines (a page's: two) and the keys' line
    const float keys_y = std::round(H - hint_line - 18 * s);
    const float py = std::round(band + 2 * sq + 74 * s);
    const float pad_top = std::round(16 * s);
    // the same on every screen (two hint lines kept): opening a page moves nothing
    const float bottom = keys_y - 2 * hint_line - 24 * s;
    const float ph = std::round(bottom - py);
    const float row_h = std::round(std::min(gh * 1.5f, std::max(gh * 1.05f, (ph - 2 * pad_top) / float(prow.size()))));
    const float lx = sx0 + 160 * s, lwid = std::max(16 * cw, 520 * s);
    const float rx = lx + lwid + 60 * s, rw = sx0 + safe - 160 * s - rx;
    // the credits: one panel across both (their lines need the room)
    const bool wide = screen == CREDITS || alone;
    if (!wide) game_panel(c, lx, py, lwid, ph, enter);
    if (!on_page) hits.clear();
    if (on_page) tab_hits.clear();
    if (!on_page) { choice_w = 0; play_arrows_w = 0; }   // Play's arrows: set again where they are drawn
    float yy = py + std::round((ph - row_h * float(prow.size())) * 0.5f);
    for (size_t i = 0; i < prow.size() && !wide; i++) {
        const bool on = int(i) == psel;
        const float ty = std::round(yy + (row_h - gh) * 0.5f);
        if (on) {
            sel_bar(c, lx + 8 * s, yy + 2 * s, lwid - 16 * s, row_h - 4 * s, (on_page ? 0.55f : 0.92f) * enter);
            c.game_text(GAME_ROW, lx + cw, ty, "▶", WHITE.alpha(enter));
        }
        c.game_text(GAME_ROW, lx + 3 * cw, ty, upper(prow[i].label), (on && !on_page ? WHITE : AMBER).alpha(enter * (on_page && !on ? 0.6f : 1.0f)));
        if (!on_page) hits.push_back(Hit{lx, yy, lwid, row_h, int(i)});
        else {   // a click on another page's row goes to that page
            const std::vector<Screen> pg = pages();
            int at = -3;
            for (size_t n = 0; n < pg.size(); n++)
                if (opens(prow[i], pg[n])) at = int(n);
            if (at >= 0) tab_hits.push_back(Hit{lx, yy, lwid, row_h, at});
        }
        yy += row_h;
    }

    // the panel beside it: the page that is open, or the one the row opens
    // (a still preview), or what the row does
    if (wide) game_panel(c, lx, py, rx + rw - lx, ph, enter);
    else game_panel(c, rx, py, rw, ph, enter);
    const Item* cur = psel < int(prow.size()) ? &prow[size_t(psel)] : nullptr;
    std::string hint;
    if (alone) {
        draw_game_rows(c, items(), sel, lx, py, rx + rw - lx, ph, enter, true);
        if (sel < int(items().size())) hint = items()[size_t(sel)].hint;
    } else if (screen == CREDITS) {
        // Back is the only item: the whole screen is its target
        hits.clear();
        hits.push_back(Hit{0, 0, W, H, 0});
        draw_game_credits(c, lx, py, rx + rw - lx, ph, enter);
    } else if (on_page) {
        draw_game_rows(c, items(), sel, rx, py, rw, ph, enter, true);
        if (sel < int(items().size())) hint = items()[size_t(sel)].hint;
    } else if (cur && cur->id == OPEN_CREDITS) {
        draw_game_credits(c, rx, py, rw, ph, enter * 0.75f);
    } else if (cur && (cur->id == OPEN_SETTINGS || cur->id == OPEN_ARCADE || cur->id == OPEN_CONTROLS)) {
        const Screen p = cur->id == OPEN_SETTINGS ? SETTINGS : cur->id == OPEN_ARCADE ? ARCADE : CONTROLS;
        draw_game_rows(c, items_for(p), -1, rx, py, rw, ph, enter * 0.75f, false);
    } else if (cur) {
        float hy = py + 40 * s;
        c.game_text(GAME_ROW, rx + 2 * cw, hy, upper(cur->label), WHITE.alpha(enter));
        hy += gh + 24 * s;
        if (cur->kind == CHOICE) {   // the main menu's Game: its value, ◀ ▶ change it
            const std::string v = upper(value_text(*cur));
            c.game_text(GAME_ROW, rx + 2 * cw, hy, "◀", WHITE.alpha(enter));
            c.game_text(GAME_ROW, rx + 4 * cw, hy, v, AMBER.alpha(enter));
            c.game_text(GAME_ROW, rx + 4 * cw + width_g(c, GAME_ROW, v) + cw, hy, "▶", WHITE.alpha(enter));
            if (cur->id == GAME && !on_page) {   // the arrows and the name: a click changes the game
                play_arrows_x = rx + 2 * cw; play_arrows_w = width_g(c, GAME_ROW, v) + 4 * cw;
                hits.push_back(Hit{play_arrows_x, hy, play_arrows_w, gh, psel});
            }
            hy += gh + 24 * s;
        }
        for (const std::string& line : wrap_g(c, GAME_HINT, cur->hint, int((rw - 4 * cw) / hint_hw))) {
            c.game_text(GAME_HINT, rx + 2 * cw, hy, line, AMBER.alpha(enter));
            hy += c.game_line_h(GAME_HINT) * 1.3f;
        }
    }
    // under the panels: a page's hint for its row, the main menu's jobs in
    // the background, the keys (a pause's race HUD darker there)
    if (base == PAUSE) {
        // (a full-colour font has no tint to stand out by: nearly black)
        const float dark = own_colours() ? 0.82f : 0.45f;
        c.rect_v(0, py + ph - 40 * s, W, 40 * s, Color(0, 0, 0, 0), Color(0, 0, 0, dark * enter));
        c.rect(0, py + ph, W, H - py - ph, Color(0, 0, 0, dark * enter));
    }
    const float hx = lx, hw = rx + rw - lx;
    float hy = py + ph + 20 * s;
    if (on_page) {
        int n = 0;
        for (const std::string& line : wrap_g(c, GAME_HINT, hint, int(hw / hint_hw))) {
            if (n++ == 2) break;
            c.game_text(GAME_HINT, hx, hy, line, Color(0.85f, 0.85f, 0.85f, enter));
            hy += hint_line;
        }
    } else if (base == MAIN && !background_note.empty()) {
        c.game_text(GAME_HINT, hx, hy, fit_g(c, GAME_HINT, background_note, int(hw / hint_hw)), Color(0.85f, 0.85f, 0.85f, enter));
    }
    // the keys
    std::string keys;
#ifdef __ANDROID__
    const bool touch = !pad_hints;   // no pad in use: fingers, and the phone's own back
#else
    const bool touch = false;
#endif
    const bool adjust = sel < int(items().size()) && (items()[size_t(sel)].kind == SLIDER || items()[size_t(sel)].kind == CHOICE || items()[size_t(sel)].kind == TOGGLE);
    if (touch) keys = capture >= 0 ? "PHONE'S BACK: CANCEL" : screen == ROMS && roms_first ? "TAP TO SELECT" : "TAP TO SELECT   PHONE'S BACK: GO BACK";
    else if (capture >= 0) keys = pad_hints ? "START CANCEL   DEL UNBIND" : "ESC CANCEL   DEL UNBIND";
    else {
        keys = "↑↓ MOVE   ";
        if (adjust) keys += "◀▶ CHANGE   ";
        const bool play_row = sel < int(items().size()) && items()[size_t(sel)].id == GAME;
        keys += pad_hints ? (play_row ? "A PLAY   B BACK" : "A SELECT   B BACK") : (play_row ? "ENTER PLAY   ESC BACK" : "ENTER SELECT   ESC BACK");
        if (screen == ROMS && roms_first)   // nowhere to go back to
            keys.resize(keys.rfind("   "));
        if (!pages().empty()) keys += pad_hints ? "   L1/R1 PAGE" : "   Q/E PAGE";
    }
    c.game_text(GAME_HINT, hx, keys_y, keys, GREY.alpha(enter));
}

// the Courses pop-up in the arcade look: one panel in the middle, its words
// in the game's font, OK / CANCEL as two rows side by side
void FrontEnd::draw_game_ask(Canvas& c) {
    const float s = c.s(), W = c.W(), H = c.H(), a = ease_out(ask_t / 0.2f);
    const float cw = c.game_cw(GAME_ROW), gh = c.game_line_h(GAME_ROW), hw = c.game_cw(GAME_HINT), hl = std::round(c.game_line_h(GAME_HINT) * 1.3f);
    c.rect(0, 0, W, H, Color(0, 0, 0, 0.6f * a));
    const float w = std::round(std::min(W - 8 * cw, std::max(34 * cw, 720 * s)));
    const AskText at = ask_words();
    std::string text;
    for (const std::string& l : at.lines) text += (text.empty() ? "" : " ") + l;
    const std::vector<std::string> lines = wrap_g(c, GAME_HINT, text, int((w - 4 * cw) / hw));
    const float row_h = std::round(gh * 1.5f), pad = std::round(gh * 1.25f);
    const float h = pad + gh + pad * 0.75f + float(lines.size()) * hl + (lines.empty() ? 0.0f : pad * 0.75f) + row_h + pad;
    const float x = std::round((W - w) * 0.5f), y = std::round((H - h) * 0.5f);
    c.rect(x, y, w, h, Color(0, 0, 0, 0.7f * a));   // over the panel's own: the menu behind does not show through
    game_panel(c, x, y, w, h, a);
    float yy = y + pad;
    c.game_text(GAME_ROW, W * 0.5f, yy, upper(at.heading), WHITE.alpha(a), CENTER);
    yy += gh + pad * 0.75f;
    for (const std::string& l : lines) { c.game_text(GAME_HINT, x + 2 * cw, yy, l, AMBER.alpha(a)); yy += hl; }
    if (!lines.empty()) yy += pad * 0.75f;
    ask_hits.clear();
    const char* labels[2] = {"OK", "CANCEL"};
    const float bw = std::round((w - 6 * cw) * 0.5f);
    for (int n = 0; n < 2; n++) {
        const float bx = x + 2 * cw + float(n) * (bw + 2 * cw);
        const bool on = ask_sel == n;
        const float ty = std::round(yy + (row_h - gh) * 0.5f);
        if (on) {
            sel_bar(c, bx, yy, bw, row_h, 0.92f * a);
            c.game_text(GAME_ROW, bx + cw, ty, "▶", WHITE.alpha(a));
        }
        c.game_text(GAME_ROW, bx + bw * 0.5f, ty, labels[n], (on ? WHITE : AMBER).alpha(a), CENTER);
        ask_hits.push_back(Hit{bx, yy, bw, row_h, n});
    }
}

// how far the race under the pause menu goes towards grey (a little: its
// colours still known, the menu's amber and red standing out)
static constexpr float PAUSE_GREY = 0.6f;

void FrontEnd::draw(Canvas& c, float time, bool over_game) {
    float s = c.s();
    float x0 = content_x(c);
    float enter = ease_out(t_screen / 0.45f);
    float slide = (1.0f - enter) * 28 * s;
    ACCENT = Color::hex(ACCENTS[std::clamp(settings->menu_colour, 0, 2)]);
    RED_BAR = Color::hex(BARS[std::clamp(settings->menu_colour, 0, 2)]);
    RED_LINE = Color::hex(LINES[std::clamp(settings->menu_colour, 0, 2)]);
    own_look = &arcade_look(game);
    tab_hits.clear();
    if (screen == OWN_SCREEN) {   // the game's own (Cab603: our course select over Daytona's, the board running it under ours)
        if (!over_game) c.background();
        if (game_screen) game_screen->draw(c, pad_hints);
        return;
    }
    const bool from_title = screen == TITLE || title_out >= 0;
    if (arcade_menu(c) && !from_title) {   // (its picture not drawn yet: black behind, Canvas::background)
        // a pause: the race's last picture stays, darker and greyer (the
        // renderer's game_desat); the main menu: the title's picture, darker
        // (none yet: the menus' own background)
        if (over_game) c.frame().game_desat = PAUSE_GREY;
        if (!over_game && c.title.ok) c.title_image();
        else if (!over_game) c.background();
        c.rect(0, 0, c.W(), c.H(), Color(0, 0, 0, over_game ? 0.5f : MAIN_DARK));
        panel_black = over_game ? 0.88f : 0.72f;
        draw_arcade_menu(c, 1.0f, true);
        if (ask_on) draw_ask(c);
        panel_black = 0.72f;
        if (out_t >= 0 && out_req != Request::Resume)
            c.rect(0, 0, c.W(), c.H(), Color(0, 0, 0, ease_in_out(out_t / out_dur)));
        return;
    }
    if (over_game) c.rect(0, 0, c.W(), c.H(), Color(0.01f, 0.02f, 0.05f, 0.55f));
    else c.background();

    float bob = std::sin(time * 0.9f) * 4 * s;
    if ((screen == TITLE || title_out >= 0) && (c.title.ok || game_look(c))) {   // (its picture not made yet: on black)
        // the arcade look's title (local/plans/INGAME_MENU_PLAN.md): the
        // attract's picture edge to edge, the logo in its sky, a chequered
        // band, PRESS START BUTTON in the game's font; going to the main
        // menu, the picture fades and the logo moves to the menu's place
        float p = screen != TITLE ? ease_in_out(title_out / TITLE_DUR) : title_in >= 0 ? 1 - ease_in_out(title_in / TITLE_DUR) : 0.0f;
        const bool arcade = game_look(c) && (screen == MAIN || title_in >= 0);   // the picture stays behind the menu, darker
        if (c.title.ok) c.title_image(arcade ? 1.0f : 1 - p);
        if (arcade) c.rect(0, 0, c.W(), c.H(), Color(0, 0, 0, MAIN_DARK * p));
        const float W = c.W(), H = c.H();
        const float band = std::round(H - 210 * s), sq = std::max(2.0f, std::round(18 * s));
        c.rect_v(0, band - 140 * s, W, H - band + 140 * s, Color(0, 0, 0, 0), Color(0, 0, 0, 0.7f * (1 - p)));
        if (own_look && own_look->band_draw) {
            own_look->band_draw(c, band + sq, 0, t_total, 1 - p);
        } else if (c.strip.ok) {
            // the game's strip (GameFont::strip) repeated across, its middle on the band's
            const float k = std::max(1.0f, std::round(arcade_look(game).strip_k * s));
            const float sw = float(c.strip.w) * k, sh = float(c.strip.h) * k;
            for (float x = std::round(-sw * 0.25f); x < W; x += sw)
                c.image_px(c.strip, x, std::round(band + sq - sh * 0.5f), sw, sh, Color(1, 1, 1, 1 - p));
        } else if (!own_look->menu_band.empty()) {   // its strip not made yet: the band of its menus
            const std::vector<uint32_t>& b = own_look->menu_band;
            const float bk = 2 * sq / float(b.size());
            for (size_t i = 0; i < b.size(); i++) {
                const float y0 = std::round(band + float(i) * bk), y1 = std::round(band + float(i + 1) * bk);
                c.rect(0, y0, W, y1 - y0, Color::hex(b[i], 1 - p));
            }
        } else {
            for (int row = 0; row < 2; row++)
                for (int k = 0; float(k) * sq < W; k++)
                    if ((k + row) % 2 == 0) c.rect(float(k) * sq, band + float(row) * sq, sq, sq, Color(0.92f, 0.92f, 0.92f, 1 - p));
                    else c.rect(float(k) * sq, band + float(row) * sq, sq, sq, Color(0.08f, 0.08f, 0.09f, 1 - p));
        }
        const float safe = std::min(W, H * 16.0f / 9.0f);
        float tw = 620 * s, mw = (arcade ? ARCADE_LOGO_W : MENU_LOGO_W) * s;
        float tx = (W - tw) * 0.5f, ty = 24 * s;
        float mx = arcade ? ARCADE_LOGO_X((W - safe) * 0.5f, safe, s) : W - x0 + 10 * s - mw, my = (arcade ? 20 : 64) * s;
        if (!arcade) draw_left_shade(c, x0, p);
        const auto moving_logo = [&] { draw_logo(c, tx + (mx - tx) * p, ty + (my - ty) * p, tw + (mw - tw) * p, 1.0f); };
        if (!arcade) moving_logo();
        // the arcade's blink: on 0.6 s, off 0.4 s
        const float ta = (1 - p) * std::min(1.0f, t_screen / 0.6f);
        const bool on = std::fmod(time, 1.0f) < 0.6f;
        if (on) c.game_text(GAME_BIG, W * 0.5f, band + 2 * sq + 24 * s, "PRESS START BUTTON", Color(1, 1, 1, ta), CENTER);
        c.game_text(GAME_HINT, W * 0.5f, H - c.game_line_h(GAME_HINT) - 18 * s,
                    upper(program.name) + " " + program.version + (program.arcade_tag.empty() ? "" : "  " + program.arcade_tag + " ") + (rows ? rows->names(game).years : std::string()), Color(0.75f, 0.75f, 0.75f, ta), CENTER);
        if (arcade && screen == MAIN) {   // (going back to the title: no menu, and no page under it to ask for)
            draw_arcade_menu(c, ease_out((title_out - 0.35f) / 0.55f), false);
        } else if (screen == MAIN) {
            float a = ease_out((title_out - 0.35f) / 0.55f);
            draw_list(c, x0, MENU_LIST_Y * s, a);
            draw_hints(c, a);
        }
        if (arcade) moving_logo();   // over the menu's band, as it is when it has arrived
    } else if (screen == TITLE || title_out >= 0) {
        float p = screen != TITLE ? ease_in_out(title_out / TITLE_DUR) : title_in >= 0 ? 1 - ease_in_out(title_in / TITLE_DUR) : 0.0f;
        // the logo moves from the middle of the title screen to the menu's top right
        float tw = 780 * s, mw = MENU_LOGO_W * s;
        float ratio = c.logo_ok() ? float(c.logo.h) / float(c.logo.w) : 0.45f;
        float tx = (c.W() - tw) * 0.5f, ty = c.H() * 0.42f - tw * ratio * 0.5f;
        float mx = c.W() - x0 + 10 * s - mw, my = 64 * s;
        float lw = tw + (mw - tw) * p;
        draw_left_shade(c, x0, p);
        c.rect_v(0, c.H() * 0.55f, c.W(), c.H() * 0.45f, Color(0.02f, 0.03f, 0.07f, 0.0f), Color(0.02f, 0.03f, 0.07f, 0.45f * (1 - p)));
        draw_logo(c, tx + (mx - tx) * p, ty + (my - ty) * p + bob, lw, 1.0f);
        float pulse = 0.55f + 0.45f * std::sin(time * 2.4f);
        float ta = (1 - p) * std::min(1.0f, t_screen / 1.2f);
        c.text(SMALL, c.W() * 0.5f, ty + tw * ratio + 70 * s, "PRESS ANY BUTTON", INK.alpha(pulse * ta), CENTER, 6);
        c.text(CAPTION, c.W() * 0.5f, c.H() - 64 * s, program.name + " " + program.version + (program.tagline.empty() ? "" : "  ·  " + program.tagline), INK.alpha(0.4f * ta), CENTER);
        if (screen == MAIN) {
            float a = ease_out((title_out - 0.35f) / 0.55f);
            draw_list(c, x0, MENU_LIST_Y * s, a);
            draw_hints(c, a);
        }
    } else if (screen == MAIN || screen == PAUSE) {
        draw_left_shade(c, x0, over_game ? 1.15f : 1.0f);
        // the logo at the top right, the left side the list's (9 rows fit at 16:9)
        float lw = (screen == PAUSE ? 480.0f : MENU_LOGO_W) * s;
        draw_logo(c, c.W() - x0 + 10 * s - lw, 64 * s + bob * (screen == PAUSE ? 0.0f : 1.0f), lw, 1.0f);
        float ly = MENU_LIST_Y * s;
        if (screen == PAUSE) {
            c.text(CAPTION, x0 - 10 * s, ly - 46 * s, pause_note.empty() ? std::string("PAUSED") : "PAUSED  ·  " + pause_note, ACCENT.alpha(enter), LEFT, 5);
        }
        draw_list(c, x0 + slide, ly, enter);
        if (screen == MAIN && !background_note.empty())   // jobs going on in the background
            c.text(CAPTION, x0 - 10 * s, c.H() - 120 * s, background_note, INK.alpha(0.55f * enter), LEFT, 2);
        draw_hints(c, enter);
    } else {
        draw_left_shade(c, x0, over_game ? 1.15f : 1.0f);
        const std::string title = screen == SETTINGS ? "Settings" : screen == ARCADE ? "Game options" : screen == CONTROLS ? "Controls"
                          : is_page(screen) ? game_page(screen).title : screen == ROMS ? "ROMs"
                          : screen == PREPARE ? "Preparing your games" : "Credits";
        // the main menu's pages as tabs (L1 / R1) over the page's title
        bool tabs = !pages().empty();
        if (tabs) draw_tabs(c, x0 - 10 * s, 40 * s, 1.0f);
        float title_y = tabs ? 100 * s : 70 * s;
        c.text(ui::TITLE, x0 - 10 * s + slide, title_y, title, INK.alpha(enter));
        float py = title_y + c.line_h(ui::TITLE) + 30 * s;
        if (screen == SETTINGS || screen == ARCADE || is_page(screen) || screen == ROMS || screen == PREPARE) draw_panel_rows(c, x0 - 30 * s + slide, py, 860 * s, enter);
        else if (screen == CONTROLS) draw_panel_rows(c, x0 - 30 * s + slide, py + 10 * s, 1040 * s, enter);
        else draw_credits(c, x0 - 30 * s + slide, py, std::min(1240 * s, c.W() - 2 * x0 + 60 * s), enter);
        if (screen == CREDITS) {
            // Back is the only item: the whole screen is its target
            hits.clear();
            hits.push_back(Hit{0, 0, c.W(), c.H(), 0});
        }
        draw_hints(c, enter);
    }
    if (ask_on) draw_ask(c);
    // the closing fade to black (Play, Quit, Quit to menu)
    if (out_t >= 0 && out_req != Request::Resume)
        c.rect(0, 0, c.W(), c.H(), Color(0, 0, 0, ease_in_out(out_t / out_dur)));
    // a fade in from black when the menu opens from nothing
    if (!over_game && t_total < 0.8f) c.rect(0, 0, c.W(), c.H(), Color(0, 0, 0, 1.0f - ease_out(t_total / 0.8f)));
}

} // namespace ui
