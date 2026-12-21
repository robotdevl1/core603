// The front end: the title screen, the main menu, settings, controls,
// credits and the pause menu over the game. Keyboard, gamepad and mouse.
// Our code (first written for SegaBassNative, ours too). TECHNICAL.md 10.
#pragma once
#include "canvas.h"
#include "settings.h"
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
    LinkHost,         // Link play: host a race (the lobby opens)
    LinkJoin,         // Link play: join join_address:join_port
    LinkStart,        // the linked race starts (the host's START, or the host's start reached a joiner)
    LinkLeave,        // out of the lobby
    GameChanged,      // the main menu's Game: the board starts again with that game (FrontEnd::game)
    CourseChosen,     // our course select (Scud's courses in Daytona 2): FrontEnd::course
    RomsChoose,       // the ROMs screen: the program opens a file dialog for zips
    RomsLook,         // the ROMs screen: look in roms/ (and the zips given before) again
    PrepareLeft,      // the PREPARE screen left (all made, or Continue in the background)
    ScudAccept,       // the Courses pop-up's OK: Scud Race's courses on (set), to be prepared now
    DriverInstall,    // Settings: the program opens a file dialog for a GPU driver's zip (Android)
    DriverRemove,     // Settings: the chosen GPU driver removed (settings->gpu_driver; back to the system's)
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
};

// one entry of the main menu's Game (Play's choice with two or more)
struct GameChoice {
    std::string set, title, help;   // help: the Play row's text before the coin line
    int tag = 0;                    // the game's own (Cab603: 1 = Daytona USA 2 + Scud)
    bool ask = false;               // when FrontEnd::scud_needs_prep: the Courses pop-up asks first
};

using GameList = std::vector<std::pair<std::string, std::string>>;   // {set, title}: the games made

class GameRows {
public:
    enum class Slot { Display, Sound, Arcade };   // Settings' Display (before Bloom), Sound (after Effects); the Game options page
    virtual ~GameRows() = default;
    // the game's rows for a slot when `set` is played; `key`: changes
    // whenever those rows would (the front end keeps them until then)
    virtual void rows(Slot slot, const std::string& set, const GameList& games, std::vector<GameRow>& out) const = 0;
    virtual int rows_key(const std::string& set, const GameList& games) const = 0;
    virtual std::string value_text(const std::string& set, int id, int action) const = 0;
    virtual bool toggle(const std::string& set, int id) const = 0;
    // a row pressed (dir 0) or stepped (-1 / 1; a CHOICE: never 0)
    virtual Request activate(const std::string& set, int id, int action, int dir) = 0;
    // the main menu: free play (Play's line), the Game's entries, which is on, choose one
    virtual bool free_play(const std::string& set) const = 0;
    virtual std::vector<GameChoice> choices(const GameList& games) const = 0;
    virtual int chosen(const std::string& set, const GameList& games) const = 0;
    virtual void choose(const GameChoice& c) = 0;
    // until core split step 5c3 (the link pages, our course select): the
    // address typed on Link play, the port, a Scud course's laps
    virtual std::string& link_address() = 0;
    virtual int link_port() const = 0;
    virtual int course_laps(int course) const = 0;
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

// The link's lobby as the menus show it; the program fills it every frame
// Android with a Qualcomm GPU: Settings > Display's GPU driver rows
// (platform/gpu_driver.h; TECHNICAL 17 "Custom GPU drivers")
struct DriverView {
    bool shown = false;
    std::vector<std::pair<std::string, std::string>> drivers;   // installed: folder (settings' gpu_driver), label
    std::string in_use;            // the GPU and driver of this run
    std::string status;            // the last install's or removal's outcome, or why the chosen one was not used
};

struct LinkView {
    int role = 0;                  // 0 none, 1 hosting, 2 connecting, 3 joined (waiting for the host)
    int joined = 0;                // hosting: the PCs in the race, this one too
    struct Host { std::string address; int port = 0, joined = 0; std::string version, why_not; };   // why_not: empty when it can be joined
    std::vector<Host> hosts;       // races heard on the network
    std::string status;            // the lobby's line
};

class FrontEnd {
public:
    void init(Settings* s, GameRows* r) { settings = s; rows = r; }
    void show_title();
    void show_main();
    void show_pause();
    // our course select over Daytona's running one (Scud Race's courses in
    // Daytona 2, TECHNICAL 15): Scud's five cards (Canvas::pictures 5-9, by
    // Scud's course index; 0-4 the photos) at the game's pixels; timed by
    // Daytona's timer (courses_left); CourseChosen with `course` (Scud's
    // index) when one is picked or the time runs out
    void show_courses(float seconds = 20);
    bool on_courses() const { return screen == COURSES; }
    // the time left on Daytona's own select timer under ours (the board runs
    // it; TECHNICAL 15 "Our course select in the window"): picked at 0
    void courses_left(float seconds) { course_time = t_screen + seconds; }
    // the cabinet's wheel alone (-1..1, controls.wheel_alone) each frame on
    // our select: once it has moved from where it rested, the course lit is
    // the wheel's place, as on Scud's own select (TECHNICAL 15 "Scud's course
    // select follows the wheel's position"); the keys' hint then goes
    void course_wheel(float w);
    // PE's select's intro, set each frame by the caller (main.cpp's
    // select_anim): which of its card parts are up (headers, maps, the
    // panel's box) and how far its layers 2 and 3 move them (game pixels);
    // Scud's cards' headers and bodies follow, so they drop in as PE's
    struct SelectAnim { bool head = true, body = true, box = true; int hx = 0, bx = 0, by = 0; } select_anim;
    int course = 0;
    // Scud's "reverse" (a mirror, TECHNICAL 15): the caller sets course_start
    // each frame while the cabinet's START is held (and course_start_shown,
    // at once: the cards' maps drawn mirrored, as Scud's select does); a pick made with it held is mirrored (course_mirror)
    bool course_start = false, course_start_shown = false;
    bool course_mirror = false;
    // after CourseChosen the screen stays black (no input) until the caller
    // leaves it: Daytona's own select, passed under it, never seen
    bool course_held = false;
    // while held: the picked course's scenery pack being made (0..1; < 0 not
    // making, plain black); the select stays up (the board held under it), its
    // panel reading PREPARING; preparing_other: another course's pack, already
    // under way, is finished first
    float course_preparing = -1;
    bool preparing_other = false;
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
    // Scud Race's courses not made yet: turning Courses to Scud Race asks
    // first (the pop-up, OK / Cancel); minutes: the estimate shown
    bool scud_needs_prep = false;
    int scud_prep_minutes = 5;
    // linked play
    LinkView link;
    DriverView drivers;
    // the games whose ROMs are there ({set, title}) and the one played: the main
    // menu's Game row (with two or more), its own Game options
    std::vector<std::pair<std::string, std::string>> games;
    std::string game = "dayto2pe";
    bool is_scud() const { return game == "scudplus"; }
    bool have_scud() const { for (auto& g : games) if (g.first == "scudplus") return true; return false; }
    bool linked = false;           // in a linked race (the pause menu says it goes on)
    std::string join_address;      // LinkJoin's target
    int join_port = 0;
    bool on_link_screens() const { return screen == LINK || screen == LOBBY; }
    bool editing() const { return edit_on; }
    void show_link(const std::string& notice);    // the Link play screen (from the main menu), with a notice
    void link_go();                               // the host's start reached this joiner: fade, then LinkStart

    Request update(float dt, const Input& in);
    // over_game: the game's picture is under the menu (pause)
    void draw(Canvas& c, float time, bool over_game);
    // the menu music's level 0..1 (fades)
    float music_level() const;

private:
    enum Screen { TITLE, MAIN, SETTINGS, CONTROLS, CREDITS, PAUSE, ARCADE, LINK, LOBBY, COURSES, ROMS, PREPARE };
    using Kind = GameRow::Kind;
    using enum GameRow::Kind;
    enum Id { PLAY, OPEN_LINK, LINK_HOST, LINK_FOUND, LINK_ADDRESS, LINK_JOIN, LINK_START, LINK_LEAVE, OPEN_SETTINGS, OPEN_CONTROLS, OPEN_CREDITS, OPEN_ARCADE, QUIT, RESUME, QUIT_TO_MENU,
              FULLSCREEN, WIDESCREEN, SHOW_FPS, SMOOTH, BLOOM, LIGHTING, TEXTURE_FILTER, MSAA, RENDER_HEIGHT, VOLUME, MUSIC_VOLUME, SFX_VOLUME, MENU_COLOUR, MAX_ASPECT, GPU_DRIVER, GPU_INSTALL, GPU_REMOVE, WHEEL_DEAD, WHEEL_RANGE, STICK_DEAD, FORCE_STRENGTH, PAD_RUMBLE, FORCE_REVERSE,
              GAME, GAME_OWN, OPEN_ROMS, ROMS_CHOOSE, ROMS_LOOK, PREPARE_CONTINUE, BIND_ACTION, RESET_BINDS, BACK, NONE };
    // GAME_OWN: the game's (GameRows), game_id its id, action its action
    struct Item { std::string label, hint; Kind kind; Id id; int action = -1; int game_id = -1; };
    struct Hit { float x, y, w, h; int index; };

    void go(Screen s, bool push = true);
    void back();
    const std::vector<Item>& items() const { return items_for(screen); }
    const std::vector<Item>& items_for(Screen scr) const;
    int first_selectable(int from, int dir) const;
    static bool selectable(Kind k) { return k != SECTION && k != NOTE && k != STATUS; }
    void rebuild_link();                          // the Link play / lobby rows from `link`, the ROMs screen's from `roms`
    Request activate(const Item& it, int dir, float mouse_x = -1);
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
    bool arcade_menu(const Canvas& c) const;
    void draw_arcade_menu(Canvas& c, float alpha, bool own_logo);
    void draw_game_credits(Canvas& c, float x, float y, float w, float h, float alpha);
    static Id page_row(Screen p);   // the menu's row that opens a page
    void draw_game_rows(Canvas& c, const std::vector<Item>& it, int cur, float x, float y, float w, float h, float alpha, bool live);
    void draw_credits(Canvas& c, float x, float y, float w, float alpha);
    Request update_courses(const Input& in);
    Request update_ask(const Input& in);
    void draw_ask(Canvas& c);
    void draw_game_ask(Canvas& c);   // the same in the arcade look
    bool alone_page() const { return screen == PREPARE || (screen == ROMS && roms_first); }   // no menu beside it
    void leave_prepare();
    void draw_scud_select(Canvas& c);   // at the game's pixels over Daytona's select (TECHNICAL 15)
    float content_x(const Canvas& c) const;
    // the main menu's (or the pause menu's) pages as tabs over a page opened
    // from it: empty when the screen is not one of them (lobby, first ROMs)
    std::vector<Screen> pages() const;
    void step_page(int dir);
    void draw_tabs(Canvas& c, float x, float y, float alpha);

    Settings* settings = nullptr;
    GameRows* rows = nullptr;      // the game's rows (its options: Settings, Game options, the main menu's Game)
    Screen screen = TITLE;
    std::vector<Screen> stack;
    bool pause_mode = false;
    int sel = 0;
    float t_screen = 0;      // seconds on this screen
    float t_total = 0;
    float title_out = -1;    // title -> main transition time (-1: not started)
    float out_t = -1;        // closing fade (Play / Quit / Resume): seconds since
    Request out_req = Request::None;
    float hl_y = -1, hl_h = 0;      // the highlight's animated position
    std::vector<float> item_anim;   // per item: selected 0..1
    std::vector<float> knob_anim;   // per item: toggle knobs, slider positions
    std::vector<Hit> hits;          // last frame's clickable rows
    std::vector<Hit> tab_hits;      // last frame's tabs (index: the page's; -1 / -2 the L1 / R1 caps)
    mutable std::vector<Item> main_dyn;   // the main menu's rows for this game
    mutable int main_key = -1;            // what main_dyn was made for
    mutable std::string main_set;
    mutable std::vector<Item> arcade_dyn; // the game's Game options
    mutable std::string arcade_key;
    mutable std::vector<Item> settings_dyn;   // Settings with the game's rows and the GPU driver rows (DriverView::shown)
    mutable std::string settings_key;
    GameChoice ask_choice;          // the Game entry the Courses pop-up is asking for
    bool pad_hints = false;
    float music_fade = 0;
    float frame_dt = 0;
    float slider_x = 0, slider_w = 0, choice_x = 0, choice_w = 0, play_arrows_x = 0, play_arrows_w = 0; // last frame's widgets (mouse; play_arrows: the main menu's Play, its game name and arrows)
    int capture = -1;               // the Controls row waiting for a key or button
    float capture_t = 0;
    float scroll = 0, scroll_target = 0; // the panel's scroll (long lists)
    std::vector<Item> link_items;   // LINK and LOBBY: rebuilt every frame
    std::string notice;             // LINK: why the last link ended or failed
    bool roms_first = false;        // ROMS: no game made yet
    bool ask_on = false;            // the Courses pop-up over the page
    int ask_sel = 0;                // its OK (0) / Cancel (1)
    float ask_t = 0;                // seconds shown
    std::vector<Hit> ask_hits;      // its buttons, last frame
    bool edit_on = false;           // the address being typed
    std::string edit_before;        // to put back on Esc
    Request pending = Request::None;   // from back(): out of the lobby
    // COURSES: the place highlighted (in Scud's left-to-right order), the
    // seconds given; the wheel: where it rested, moved since, its last place
    int course_pos = 1;
    float course_time = 20;
    float wheel_rest = 0;
    bool wheel_seen = false, wheel_on = false;
    int wheel_pos = -1;
};

} // namespace ui
