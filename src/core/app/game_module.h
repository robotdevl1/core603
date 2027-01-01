// A game on the core's window (core split step 6b; TECHNICAL 18): the hooks
// app::run calls, grouped by the thread that calls them, and what the shell
// lends them (app::Shell). One object per program (Cab603's: cab::Module);
// its hooks run per frame or per event, never per polygon. Our code (MIT).
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace m3 { struct Inputs; class Model3; struct Scene; struct TileMem; struct WideLayout; }
namespace ui { class FrontEnd; class Canvas; class Preparer; class GameRows; class GameScreen; struct Settings; struct GameLines; struct Input; struct ProgramText; struct ActionSet; struct ActionState; }

namespace app {

class HeadlessGame;   // headless.h

// MENU: the front end over its own background, the board running unseen
// (its sound dropped); GAME: the board shown; PAUSED: the board stopped under
// the pause menu; SCREEN: a game's own screen (ui::GameScreen) over its
// running board (Cab603: our course select over Daytona's)
enum Mode { MENU, GAME, PAUSED, SCREEN };

// the link between PCs, as far as the shell must know it: LINKED runs in
// lock-step (no pause hold, no fast boot, the board's saves are the link's)
enum class Link { NONE, STARTING, LINKED, ENDING };

// a game in the main menu's Game row (when its set is made)
struct GameSet { std::string set, title; };

// what a game hands from the game thread to the picture with each frame
// (beside the scene and the tile memories): one per slot, made once
// (GameModule::new_extra), filled by publish, read by the picture hooks
struct FrameExtra { virtual ~FrameExtra() = default; };

// the texture sheets' copy the renderer draws from: changed under mu,
// version raised with every change
struct SheetCopy {
    std::vector<uint16_t>& sheet0;
    std::vector<uint16_t>& sheet1;
    uint64_t& version;
    std::mutex& mu;
};

// the state dump's history (a row a second): the game's numbers
struct GameNumbers { int game_mode = -1, course = -1, special = -1; bool making = false; };

// what the shell lends a game's hooks (app::run makes it, before the board's
// first load; valid until the program ends)
struct Shell {
    ui::FrontEnd& fe;
    ui::Canvas& canvas;
    ui::Settings& settings;
    ui::Preparer& prep;
    m3::Model3& board;
    std::atomic<int>& mode;        // Mode (set by the main thread)
    std::atomic<bool>& restart;    // the game thread: save, then power the board on again
    const std::string& data_root;  // data/
    const std::string& save;       // the player's folder
    const std::string& cur_set;    // the game shown (the main thread's)
    bool has_audio = false;        // a sound device
    std::function<bool(const std::string&)> have_set;              // its ROMs made
    std::function<std::string(const std::string&)> save_dir;       // <save>/<set>, made
    std::function<void()> save_settings, layout, clear_audio, enter_game, change_game, prep_add, to_menu;
    std::function<void(double)> prep_view;                         // PREPARE's rows looked at again
    std::function<void(ui::GameScreen*)> show_screen;              // mode SCREEN: the game's screen over its board
    std::function<void(const std::vector<int16_t>&)> put_audio;    // to the sound device (either thread)
    std::function<int()> audio_queued;                             // bytes waiting in it
    std::function<double()> clock;                                 // seconds since the start
};

class GameModule {
public:
    virtual ~GameModule() = default;

    // ---- identity
    virtual std::string name() const = 0;                  // the program ("Cab603")
    virtual std::string version() const = 0;
    virtual ui::ProgramText program_text() const = 0;      // the menus' name, title lines and credits (frontend.h)
    virtual std::vector<GameSet> sets() const = 0;         // the menu's games, in order (made or not)
    virtual std::vector<std::string> prepare_sets() const = 0;   // every set PREPARE looks at, in order
    virtual std::string romsets() const = 0;               // its table of sets (romsets.json's text: roms::use_table)
    virtual std::string window_title(const std::string& set) const = 0;
    virtual std::string roms_title(const std::string& set) const = 0;   // the ROMs screen's row
    virtual std::string roms_hint(const std::string& set) const = 0;    // after it when missing ("(scud.zip?)")
    virtual std::string usage() const = 0;                 // the game's options, for --help
    // a game's option on the command line (next(): its value): false, not the game's
    virtual bool arg(const std::string&, const std::function<std::string()>&) { return false; }
    // its part of cab603_headless (app::headless, headless.h), or null: the board alone
    virtual HeadlessGame* headless() { return nullptr; }

    // ---- set-up (main thread, once, in this order)
    virtual bool bloom_by_default() const { return false; }   // bloom on for new players, and in Quality's Medium and up
    virtual void register_looks() = 0;                     // first: the sets' arcade looks
    // its cabinet's actions (ui/bindings.h: their bindings, the Controls
    // page), or null: the driving cabinet's. Given, cabinet turns them into
    // the board's inputs (main thread, each frame: ui::Controls::update)
    virtual const ui::ActionSet* actions() { return nullptr; }
    virtual void cabinet(const ui::ActionState&, m3::Inputs&) {}
    virtual ui::GameLines* lines() = 0;                    // its lines in settings.ini
    virtual ui::GameRows* rows() = 0;                      // its rows in the menus
    virtual std::unique_ptr<m3::WideLayout> wide_layout() = 0;
    virtual void render_flags() = 0;                       // the display settings applied (each set_output)
    virtual void prepare(Shell&) = 0;                      // the shell lent: PREPARE's jobs registered
    virtual std::vector<std::string> prepare_tags() = 0;   // PREPARE's tagged jobs wanted now
    virtual void prep_looked() = 0;                        // PREPARE's files looked at (once a second)
    virtual void attach(m3::Model3&) = 0;                  // the board's hooks, before its first load
    virtual void save_moved(const std::string& save) = 0;  // older saves into their places (after the first load)
    virtual void board_ready() = 0;                        // after the first power-on and eeprom_in
    virtual void stop() = 0;                               // the program ends (threads left to it)

    // ---- board life (game thread)
    virtual Link link() const = 0;
    // a restart: what the game changed undone; false: the board's saves are
    // not written (a linked session ends: its EEPROM was the link's)
    virtual bool before_restart(m3::Model3&) = 0;
    virtual void set_loaded(m3::Model3&) = 0;              // another set loaded on the board
    virtual void eeprom_in(m3::Model3&, bool first) = 0;   // the board's EEPROM loaded (first: at the start)
    virtual void link_start(m3::Model3&) = 0;              // the restart's last step before power-on
    virtual void music(int mode) = 0;                      // each loop: the menus' music
    virtual bool hold(m3::Model3&) = 0;                    // true: no frame now (the game's screen waits)
    virtual bool booted(m3::Model3&) = 0;                  // its boot screens over (they run fast)
    virtual bool fast(m3::Model3&) = 0;                    // frames as fast as they go now
    // a --press name active this frame (as HeadlessGame::press), asked before
    // the core's names: true, the game took it (inputs() is called next)
    virtual bool press(m3::Model3&, const std::string& name) { (void)name; return false; }
    virtual void inputs(m3::Model3&) = 0;                  // before the frame (the cabinet's set)
    virtual void after_frame(m3::Model3&) = 0;
    virtual void scene(m3::Model3&, m3::Scene&) = 0;       // a new 3D scene, before it is built
    virtual std::string slow_status(m3::Model3&) = 0;      // the slow-play report's words
    virtual void numbers(m3::Model3&, GameNumbers&) = 0;   // each frame: the history's
    virtual std::string dump_state(m3::Model3&) = 0;       // game.txt's state line (its part)
    virtual void dump(FILE*, m3::Model3&, const m3::Scene*) = 0;   // game.txt: its own lines
    // the board's sound before it goes out (mode: Mode); true: heard on SCREEN too
    virtual bool audio(m3::Model3&, int mode) = 0;
    virtual void sheets(m3::Model3&, SheetCopy&, bool tex_changed) = 0;   // the sheets' copy, the game's changes
    virtual std::unique_ptr<FrameExtra> new_extra() = 0;
    virtual void publish(m3::Model3&, m3::TileMem&, FrameExtra*) = 0;

    // ---- the picture (main thread)
    virtual int layers_key(int mode) = 0;                  // changed: the tile layers drawn again
    virtual void below(const FrameExtra*, const m3::Scene*, uint32_t* px, int width, int mode) = 0;
    virtual void above(const FrameExtra*, uint32_t* px, int width) = 0;
    virtual const uint32_t* overlay(const FrameExtra*, int width) = 0;   // a layer over all, or null
    // texture sheet pages 2-3 for the renderer (pages[0..1]): their owner, or null
    virtual const void* graft_sheets(const m3::Scene*, const uint16_t* pages[2], std::shared_ptr<const void>& hold) = 0;

    // ---- main thread, per frame and per request
    virtual void frame_start(double now) = 0;              // before the events
    virtual bool frame_input(double now) = 0;              // after them; false: the rest of the frame left out
    // on its GameScreen: the wheel's place (steering alone, -1..1), the
    // accelerator pressed, START held (its key or a pad's Start), a pad
    // stepping sideways (the menus' own stepping: the wheel then left be)
    virtual void screen_input(float wheel, bool go, bool start, bool pad_sideways, ui::Input&) = 0;
    virtual void request(double now) = 0;                  // ui::Request::Game
    virtual void settings_changed() = 0;
    virtual void arcade_changed() = 0;
    virtual void game_chosen() = 0;                        // the main menu's Game changed (before the switch)
    virtual void game_changed() = 0;                       // the game thread loaded it
    virtual void quit_to_menu() = 0;
    virtual bool pad_racing() = 0;                         // a pad's Start: the pause menu at once
    virtual bool pad_selecting() = 0;                      // ... the cabinet's START held
    virtual int next_view() { return -1; }                 // the VIEW button (0..3) Change view presses next (Controls::next_view); -1: not known
};

// the window's program: the shell around a game (run.cpp)
int run(GameModule& game, int argc, char** argv);

} // namespace app
