// The front end: the title screen, the main menu, settings, controls,
// credits and the pause menu over the game. Keyboard, gamepad and mouse.
// Our code (first written for Reel603, ours too). TECHNICAL.md 10.
#pragma once
#include "canvas.h"
#include "settings.h"
#include <functional>
#include <string>
#include <vector>

namespace ui {

enum class Nav { Up, Down, Left, Right, Accept, Back, PrevPage, NextPage };   // PrevPage / NextPage: L1 / R1, Q / E, PgUp / PgDn (the submenus' tabs)

struct Input {
    std::vector<Nav> nav;
    bool any_press = false;        // any key or button (the title screen)
    float mouse_x = -1, mouse_y = -1;
    bool mouse_moved = false, mouse_click = false;
    bool pad = false;              // the last input came from a gamepad (button hints)
    // for changing the controls: what was pressed this frame, by SDL's names
    std::string key_name;          // a key went down ("Z", "Left Shift")
    std::string pad_name;          // a pad button went down or a stick/trigger moved far ("a", "leftx-")
    bool cancel = false;           // Esc or the pad's Start: stop waiting for a press
    bool clear = false;            // Delete: unbind
    std::string text;              // typed text (an address being typed)
    bool backspace = false;        // Backspace (with repeat)
};

enum class Request {
    None,
    Play,             // leave the menu, start (or restart) the game
    Resume,           // close the pause menu
    QuitToMenu,       // from the pause menu: stop the game, back to the main menu
    Quit,             // leave the program
    SettingsChanged,  // apply and save (display, sound)
    ArcadeChanged,    // the arcade's settings changed (saved; into the EEPROM when the board next starts)
    ControlsChanged,  // a key or pad binding changed (saved; used at once)
    GameChanged,      // the main menu's Game: the board starts again with that game (FrontEnd::game)
    RomsChoose,       // the ROMs screen: the program opens a file dialog for zips
    RomsLook,         // the ROMs screen: look in roms/ (and the zips given before) again
    PrepareLeft,      // the PREPARE screen left (all made, or Continue in the background)
    DriverInstall,    // Settings: the program opens a file dialog for a GPU driver's zip (Android)
    DriverRemove,     // Settings: the chosen GPU driver removed (settings->gpu_driver; back to the system's)
    Game,             // the game's own (from its GameRows, pages or GameScreen; the game keeps which: Cab603's cab::Asks)
};

// A game's rows in the core's pages (core split step 5c2; TECHNICAL 18):
// Settings' rows of its own, its Game options page, the main menu's Game
// choice. The front end asks the game's GameRows for them, their values and
// what a press does; it keeps none of the game's options itself.
struct GameRow {
    // BUTTON .. STATUS: as FrontEnd draws them (NOTE: a line of text, not
    // selectable; STATUS: label and hint, not selectable); SLOT: a place in the
    // core's lists where a game's rows go (action: the Slot)
    enum Kind { BUTTON, TOGGLE, SLIDER, CHOICE, SECTION, BIND, NOTE, EDIT, STATUS, SLOT };
    std::string label, hint;
    Kind kind = BUTTON;
    int id = 0;          // the game's own; < 0: the page's Back (Game options), with the game's hint
    int action = -1;     // the game's own (a course, ...)
    bool lit = false;    // a NOTE drawn in the accent colour (a page's first line: what goes on)
    bool press = false;  // a CHOICE whose press does something of its own (a sound test plays): activate with dir 0; left / right and its arrows step
};

// one entry of the main menu's Game (Play's choice with two or more)
struct GameChoice {
    std::string set, title, help;   // help: the Play row's text before the coin line
    int tag = 0;                    // the game's own (Cab603: 1 = Daytona USA 2 + Scud)
    bool ask = false;               // the pop-up asks first (GameRows::ask_text; its OK: ask_accept)
};

// what a game row's press does in the menus besides its Request (core split step 5c3)
struct PageMove {
    int open = -1;       // open the game's page (GameRows::page)
    bool back = false;   // back, as the Back key
    bool fade = false;   // fade out as Play does (the music down), then the Request
    int edit = -1;       // type into that EDIT row's text (GameRows::edit_text)
};

// one of a game's own pages (Cab603: Link play, its lobby), drawn as the core's pages
struct GamePage {
    std::string title, caps;   // "Link play"; the arcade look's and the tab's "LINK PLAY"
    int parent = -1;           // the page it is opened from (-1: the main menu)
    int opener = -1;           // the game's row (id) there that opens it: selected again on Back
    bool tab = false;          // among the main menu's pages (L1 / R1), before the core's
};

// the pop-up asking before a GameChoice with `ask`
struct AskText {
    std::string heading;              // the arcade look: in capitals
    std::vector<std::string> lines;   // Outfit's lines; the arcade look joins them with spaces and wraps
};

// the program as the menus name it (the game's: GameModule::program_text;
// the core names none): the title screens' lines, the bar's caption, the
// credits' lines before the core's thanks (TECHNICAL 18 "phase 1's finish")
struct ProgramText {
    struct Credit { Style st; std::string text; bool heading; };   // heading: CAPTION in the accent
    std::string name = "core603", version;
    std::string tagline;      // the title: name version  ·  tagline
    std::string arcade_tag;   // the arcade look's title: NAME version  arcade_tag years
    std::string caption;      // the menus' bar: name  ·  caption
    std::vector<Credit> credits;
    // the programs' names (the usage, the hints), the ROMs pages' words
    // (the game's zips; the Android app's id for its files folder)
    std::string program = "core603", headless = "core603_headless";
    std::string roms_help = "Add games from your zips (MAME's sets).";   // the main menu's ROMs row
    // the menus' lines under Resume, Game options (the main menu's) and Controls
    std::string resume_help = "Back to the race.";
    std::string arcade_help = "The arcade's own settings: race, laps, difficulty, free play, region, the announcer.";
    std::string controls_help = "See and change the keys, gamepad buttons and wheel inputs.";
    // Settings' lines under Lighting, Bloom, Music and Effects
    std::string lighting_help = "Enhanced: light worked out for every pixel, and the Real3D's own shine on cars and glass. Arcade: as MAME draws it.";
    std::string bloom_help = "A soft glow round the brightest things: lamps, torches, tail lights and the sun's glints on the cars. Off: the arcade's picture.";
    std::string music_help = "The music board: the races' music and the menu's.";
    std::string music_label = "Music";   // its name, where it moves the menus' music only
    std::string effects_help = "The sound board: engines, crashes, the announcer.";
    std::string voice_help;    // the Voices slider's line; empty: the game has none (BoardHooks::voice_samples)
    std::string engine_help;   // the Engine slider's line; empty: the game has none (BoardHooks::engine_samples)
    std::string engine_label = "Engine";   // its name, where the samples are something else (a siren)
    bool engine_half = true;   // at the first start half the effects; false: as loud as they are
    std::string zips = "your game's zips (MAME's sets)";                  // "Pick the zips ...: <zips>."
    std::string zip_names;    // "... for zips named <zip_names>." (empty: the sentence left out)
    std::string app_id;       // Android: Android/data/<app_id>/files/
};

// a game's name where no logo is made yet, and its copyright years (the title)
struct GameNames { std::string name, sub, years; };

using GameList = std::vector<std::pair<std::string, std::string>>;   // {set, title}: the games made

class GameRows {
public:
    enum class Slot { Display, Sound, Arcade, Main };   // Settings' Display (before Bloom), Sound (after Effects); the Game options page; the main menu (after Play)
    virtual ~GameRows() = default;
    // the game's rows for a slot when `set` is played; `key`: changes
    // whenever those rows would (the front end keeps them until then)
    virtual void rows(Slot slot, const std::string& set, const GameList& games, std::vector<GameRow>& out) const = 0;
    virtual int rows_key(const std::string& set, const GameList& games) const = 0;
    virtual std::string value_text(const std::string& set, int id, int action) const = 0;
    virtual bool toggle(const std::string& set, int id) const = 0;
    // a row pressed (dir 0) or stepped (-1 / 1; a CHOICE: never 0); `move`: a page to open, ...
    virtual Request activate(const std::string& set, int id, int action, int dir, PageMove& move) = 0;
    // Settings' Quality (Settings::QUALITIES, 0 Lowest .. 4 Highest): the game's own picture
    // rows set to a level, whether they stand at it; kept (a player's Custom) and put back
    virtual void set_quality(int level) { (void)level; }
    virtual bool quality_is(int level) const { (void)level; return true; }
    virtual void reset_settings() {}   // Settings' Reset to defaults: the game's own rows on that page
    virtual void keep_quality() {}
    virtual void restore_quality() {}
    // the main menu: free play (Play's line), the Game's entries, which is on, choose one
    virtual bool free_play(const std::string& set) const = 0;
    virtual std::vector<GameChoice> choices(const GameList& games) const = 0;
    virtual int chosen(const std::string& set, const GameList& games) const = 0;
    virtual void choose(const GameChoice& c) = 0;
    // the pop-up before a choice with `ask`, and its OK
    virtual AskText ask_text(const GameChoice& c) const { (void)c; return {}; }
    virtual Request ask_accept(const GameChoice& c) { choose(c); return Request::None; }
    virtual GameNames names(const std::string& set) const { return {set, "", ""}; }
    // the game's own pages (step 5c3): their rows made every frame (rows'
    // ids are the game's, as above: activate); Back pressed on one; shown
    // from its tab or opened from a row; an EDIT row's text (typed into)
    virtual int page_count() const { return 0; }
    virtual GamePage page(int p) const { (void)p; return {}; }
    virtual void page_rows(int p, std::vector<GameRow>& out) { (void)p; out.clear(); }
    virtual Request page_back(int p) { (void)p; return Request::None; }
    virtual void page_shown(int p) { (void)p; }
    virtual std::string* edit_text(int id) { (void)id; return nullptr; }
};

// a game's own screen over its running board (Cab603: our course select
// over Daytona's, TECHNICAL 15): FrontEnd::show_screen; the front end hands
// it each frame and draws nothing of its own (over_game: the game under it)
class GameScreen {
public:
    virtual ~GameScreen() = default;
    virtual Request update(const Input& in, float t_screen, float dt) = 0;
    virtual void draw(Canvas& c, bool pad_hints) = 0;
};

// the ROMs screen as the program fills it every frame (TECHNICAL 16)
struct RomsView {
    struct Game { std::string title, state; bool ready = false; };
    std::vector<Game> games;
    std::string status;            // what the import is doing, or what went wrong
    bool busy = false;             // an import running (the buttons wait)
    std::string making;            // the first start, the zips made: the game whose menus are being made (its font), or empty
    float making_progress = 0;     // 0..1
    std::string folder = "roms";   // the folder looked in
    std::vector<std::string> elsewhere;   // the other programs' folders also looked in (zips by name), as shown
};

// the PREPARE screen as the program fills it every frame (TECHNICAL 16, "One preparing step")
struct PrepareView {
    struct Row { std::string name, state; bool done = false; };
    std::vector<Row> rows;
    float progress = 0;            // all of them, 0..1
    bool done = false;             // every job ended
    std::vector<std::string> logos_making;   // games whose font is still being made (Preparer::logos_making)
    float menus_progress = 0;      // the starting game's way to its font (the first start's ROMs screen)
};

// Android with a Qualcomm GPU: Settings > Display's GPU driver rows
// (platform/gpu_driver.h; TECHNICAL 17 "Custom GPU drivers")
struct DriverView {
    bool shown = false;
    std::vector<std::pair<std::string, std::string>> drivers;   // installed: folder (settings' gpu_driver), label
    std::string in_use;            // the GPU and driver of this run
    std::string status;            // the last install's or removal's outcome, or why the chosen one was not used
};

class FrontEnd {
public:
    void init(Settings* s, GameRows* r, ProgramText p = {}) { settings = s; rows = r; program = std::move(p); }
    void show_title();
    void show_main();
    void show_pause();
    // a game's own screen over its running board (GameScreen; Cab603's
    // course select), until the game shows a menu again
    void show_screen(GameScreen* gs);
    bool on_game_screen() const { return screen == OWN_SCREEN; }
    bool in_pause() const { return pause_mode; }
    bool closing() const { return out_t >= 0; }
    bool capturing() const { return capture >= 0; }
    bool on_arcade_screen() const { return screen == ARCADE; }
    // the ROMs screen: the games the zips make, and ways to give them. first:
    // no game made yet (no title, no way back: Quit)
    RomsView roms;
    void show_roms(bool first);
    bool on_roms() const { return screen == ROMS; }
    // the PREPARE screen: what is made from the ROMs after the import; left
    // (PrepareLeft) when all is made or on Continue in the background, back
    // to the screen it was opened over (first: the title)
    PrepareView prep;
    void show_prepare(bool first);
    bool on_prepare() const { return screen == PREPARE; }
    // the main menu's line while jobs go on in the background (empty: none)
    std::string background_note;
    DriverView drivers;
    bool hdr_offered = false;   // the window's screen takes HDR10: its two rows shown (the shell sets it)
    // the games whose ROMs are there ({set, title}) and the one played: the main
    // menu's Game row (with two or more), its own Game options
    std::vector<std::pair<std::string, std::string>> games;
    std::string game;   // the set shown (the shell sets it)
    std::string pause_note;        // under the pause menu's name (Cab603: a linked race goes on), in capitals
    bool editing() const { return edit_on; }
    // the game's pages: the one shown (-1 none); open one from the main
    // menu (with its parents under it); on a page, fade out as Play does and
    // then give `r` (Cab603: the host's start reached this joiner)
    int page_on() const { return screen >= GAME_PAGE ? int(screen) - GAME_PAGE : -1; }
    void show_page(int p);
    void fade_out(Request r);

    Request update(float dt, const Input& in);
    // what the player's last input did to the menus, for a game with sounds
    // for them (Siren603): called from update(), at most once a call; not for
    // what the menus do by themselves (a page left when its jobs are done)
    enum class Did { MOVED, CHANGED, OPENED, WENT_BACK };   // another row; a row's value; a page, a question or a closing fade; Back
    std::function<void(Did)> did;
    // over_game: the game's picture is under the menu (pause)
    void draw(Canvas& c, float time, bool over_game);
    // the menu music's level 0..1 (fades)
    float music_level() const;

private:
    enum Screen { TITLE, MAIN, SETTINGS, CONTROLS, CREDITS, PAUSE, ARCADE, OWN_SCREEN, ROMS, PREPARE, GAME_PAGE = 100 };   // GAME_PAGE + p: the game's page p
    using Kind = GameRow::Kind;
    using enum GameRow::Kind;
    enum Id { PLAY, OPEN_SETTINGS, OPEN_CONTROLS, OPEN_CREDITS, OPEN_ARCADE, QUIT, RESUME, QUIT_TO_MENU,
              QUALITY, FULLSCREEN, WIDESCREEN, SHOW_FPS, SMOOTH, BLOOM, AMBIENT_OCCLUSION, MOTION_BLUR, HDR, HDR_WHITE, CRT_LOOK, CRT_LINES, CRT_GAPS, CRT_CURVE, LIGHTING, TEXTURE_FILTER, MSAA, RENDER_HEIGHT, SCALE_3D, VOLUME, MUSIC_VOLUME, SFX_VOLUME, VOICE_VOLUME, ENGINE_VOLUME, MENU_COLOUR, MAX_ASPECT, GPU_DRIVER, GPU_INSTALL, GPU_REMOVE, WHEEL_DEAD, WHEEL_RANGE, STICK_DEAD, FORCE_STRENGTH, PAD_RUMBLE, FORCE_REVERSE,
              GAME, GAME_OWN, OPEN_ROMS, ROMS_CHOOSE, ROMS_LOOK, PREPARE_CONTINUE, BIND_ACTION, RESET_BINDS, RESET_SETTINGS, BACK, NONE };
    // GAME_OWN: the game's (GameRows), game_id its id, action its action
    struct Item { std::string label, hint; Kind kind; Id id; int action = -1; int game_id = -1; bool lit = false; bool press = false; };   // lit, press: GameRow's
    struct Hit { float x, y, w, h; int index; };

    void go(Screen s, bool push = true);
    void back();
    const std::vector<Item>& items() const { return items_for(screen); }
    const std::vector<Item>& items_for(Screen scr) const;
    int first_selectable(int from, int dir) const;
    static bool selectable(Kind k) { return k != SECTION && k != NOTE && k != STATUS; }
    void rebuild_live();                          // the rows made every frame: a game page's (GameRows::page_rows), the ROMs and PREPARE screens'
    static bool is_page(Screen s) { return s >= GAME_PAGE; }
    GamePage game_page(Screen s) const { return rows && is_page(s) ? rows->page(int(s) - GAME_PAGE) : GamePage{}; }
    Screen root_page(Screen s) const;             // a game page's top one (opened from the main menu)
    bool opens(const Item& row, Screen p) const;  // the main menu's row that opens page p (its root)
    void start_out(Request r, float dur, bool music);   // the closing fade, then r
    Request activate(const Item& it, int dir, float mouse_x = -1);
    static int slider_max(int id) { return id == VOLUME ? Settings::VOLUME_MAX : 100; }   // a slider's right end
    std::string value_text(const Item& it) const;
    bool toggle_value(const Item& it) const;
    // the pages' lists with the game's rows in their SLOTs
    void expand(const std::vector<Item>& core, const std::string& set, std::vector<Item>& out) const;
    int choice_dir(int dir, float mx) const;   // a CHOICE's step: the mouse's side, else dir (0: 1)

    void draw_left_shade(Canvas& c, float x0, float strength);
    void draw_logo(Canvas& c, float x, float y, float w, float alpha);
    void draw_list(Canvas& c, float x0, float y0, float alpha);
    void draw_panel_rows(Canvas& c, float x, float y, float w, float alpha);
    void draw_hints(Canvas& c, float alpha);
    // the arcade look (the game's font): the pause and main menus and their
    // pages; `alpha` fades it in (from the title), `own_logo`: draw the logo
    bool game_look(const Canvas& c) const;
    bool arcade_menu(const Canvas& c) const;
    void draw_arcade_menu(Canvas& c, float alpha, bool own_logo);
    void draw_game_credits(Canvas& c, float x, float y, float w, float h, float alpha);
    void draw_game_rows(Canvas& c, const std::vector<Item>& it, int cur, float x, float y, float w, float h, float alpha, bool live);
    void draw_credits(Canvas& c, float x, float y, float w, float alpha);
    int quality_level() const;                 // Settings::QUALITIES' one the settings stand at, -1 Custom
    void step_quality(int dir);
    AskText ask_words() const;                 // the pop-up's: quitting, or the game's (GameRows::ask_text)
    Request update_menus(float dt, const Input& in);   // update() without `did`
    Request update_ask(const Input& in);
    void draw_ask(Canvas& c);
    void draw_game_ask(Canvas& c);   // the same in the arcade look
    bool alone_page() const { return screen == PREPARE || (screen == ROMS && roms_first); }   // no menu beside it
    void leave_prepare();
    float content_x(const Canvas& c) const;
    // the main menu's (or the pause menu's) pages as tabs over a page opened
    // from it: empty when the screen is not one of them (lobby, first ROMs)
    std::vector<Screen> pages() const;
    void step_page(int dir);
    void draw_tabs(Canvas& c, float x, float y, float alpha);

    Settings* settings = nullptr;
    ProgramText program;           // the program's name and lines (the game's)
    GameRows* rows = nullptr;      // the game's rows (its options: Settings, Game options, the main menu's Game)
    Screen screen = TITLE;
    std::vector<Screen> stack;
    bool pause_mode = false;
    int sel = 0;
    float t_screen = 0;      // seconds on this screen
    float t_total = 0;
    float title_out = -1;    // title -> main transition time (-1: not started)
    float title_in = -1;     // main -> title (Back): seconds since (-1: not)
    float out_t = -1;        // closing fade (Play / Quit / Resume): seconds since
    Request out_req = Request::None;
    float out_dur = 0;       // its length
    bool out_music = false;  // the menu music fades with it (Play, Quit, a game's fade)
    float hl_y = -1, hl_h = 0;      // the highlight's animated position
    std::vector<float> item_anim;   // per item: selected 0..1
    std::vector<float> knob_anim;   // per item: toggle knobs, slider positions
    std::vector<Hit> hits;          // last frame's clickable rows
    std::vector<Hit> tab_hits;      // last frame's tabs (index: the page's; -1 / -2 the L1 / R1 caps)
    mutable std::vector<Item> pause_dyn;  // the pause's rows with the program's words
    mutable std::vector<Item> main_dyn;   // the main menu's rows for this game
    mutable int main_key = -1;            // what main_dyn was made for
    mutable std::string main_set;
    mutable std::vector<Item> arcade_dyn; // the game's Game options
    mutable std::string arcade_key;
    mutable std::vector<Item> settings_dyn;   // Settings with the game's rows and the GPU driver rows (DriverView::shown)
    mutable std::string settings_key;
    Settings custom;                // Quality left Custom: what it was, to step back to (this run)
    bool custom_kept = false;
    GameChoice ask_choice;          // the Game entry the Courses pop-up is asking for
    bool pad_hints = false;
    float music_fade = 0;
    float frame_dt = 0;
    float slider_x = 0, slider_w = 0, choice_x = 0, choice_w = 0, play_arrows_x = 0, play_arrows_w = 0; // last frame's widgets (mouse; play_arrows: the main menu's Play, its game name and arrows)
    int capture = -1;               // the Controls row waiting for a key or button
    float capture_t = 0;
    float scroll = 0, scroll_target = 0; // the panel's scroll (long lists)
    std::vector<Item> live_items;   // a game page, ROMS and PREPARE: rebuilt every frame
    bool roms_first = false;        // ROMS: no game made yet
    bool ask_on = false;            // the Courses pop-up over the page
    bool ask_quit = false;          // the pop-up is the title's: quit?
    bool ask_reset = false;         // the pop-up is Settings': reset?
    int ask_sel = 0;                // its OK (0) / Cancel (1)
    float ask_t = 0;                // seconds shown
    std::vector<Hit> ask_hits;      // its buttons, last frame
    bool edit_on = false;           // a game's text being typed (an address)
    int edit_id = -1;               // its row (GameRows::edit_text)
    std::string edit_before;        // to put back on Esc
    Request pending = Request::None;   // from back(): out of the lobby
    GameScreen* game_screen = nullptr;   // OWN_SCREEN's
};

} // namespace ui
