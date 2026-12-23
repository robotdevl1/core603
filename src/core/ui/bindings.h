// The player's controls: for each of the cabinet's inputs one keyboard key
// and one controller input, kept in save/settings.ini. Stored as SDL's own
// names (key names such as "Left" or "Right Shift"; gamepad strings such as
// "a", "leftx-", "righttrigger"; for wheels and other joysticks that are
// not gamepads "jbutton3", "jaxis0-", "jaxis2~-", "jhat0up") so this part
// needs no SDL; ui/controls.cpp turns them into reads. Our code.
// TECHNICAL.md 9. The actions are a table: the driving cabinet's below
// (the default), or a game's own (set_actions, TECHNICAL 9 "A game's own
// actions").
#pragma once
#include <string>
#include <vector>

namespace ui {

// the driving cabinet's actions: the default table's, in its order
enum Action {
    STEER_LEFT, STEER_RIGHT, ACCEL, BRAKE,
    SHIFT_UP, SHIFT_DOWN, GEAR1, GEAR2, GEAR3, GEAR4,
    VIEW_CHANGE, VIEW1, VIEW2, VIEW3, VIEW4,
    START, SPECIAL, COIN, TEST, SERVICE,
    ACTION_COUNT
};

struct Binding {
    std::string key;   // SDL key name; "" = none
    std::string pad;   // controller input (see above); "" = none
};

// one of a cabinet's actions: its settings.ini name, its label in the
// Controls page, its default key and pad input, its section (an index into
// ActionSet::sections); steer: a wheel's half axis reaches 1 at the wheel's
// range (Settings::wheel_range), and the joystick it is bound to gets the
// force feedback (Controls::steer_device)
struct ActionDef {
    const char* id;
    const char* label;
    const char* key;
    const char* pad;
    int section = 0;
    bool steer = false;
};

// a game's actions, in the Controls page's order (under its sections);
// left, right: its two steering actions, -1 none. Given, the wheel's and
// force feedback's rows come after the first section, and keys steer eased
// (ActionState::steer); force_help: that row's text, "" the core's;
// start: the cabinet's START action (the pad's Start tapped or held presses
// it), -1 none; mouse: the action that takes the mouse for the cabinet in
// play and lets it go again (ActionState::mouse), -1 none: the mouse is the
// menus' alone
struct ActionSet {
    std::vector<std::string> sections;
    std::vector<ActionDef> actions;
    int start = -1;
    int mouse = -1;
    int left = -1, right = -1;
    std::string force_help;
    bool wheel() const { return left >= 0 && right >= 0; }
};

// a game's own actions instead of the driving cabinet's: at start-up, before
// any Settings is made (written once, read-only after; app::run calls it
// with GameModule::actions())
void set_actions(const ActionSet& set);
const ActionSet& actions();             // the table in use
bool driving_actions();                 // it is the driving cabinet's (the default)
inline int action_count() { return int(actions().actions.size()); }

struct Bindings {
    std::vector<Binding> b;
    Bindings();                         // the defaults (the table in use)
    Binding& operator[](int a) { return b[size_t(a)]; }
    const Binding& operator[](int a) const { return b[size_t(a)]; }
};

const char* action_label(int a);        // "Steer left"
const char* action_key(int a);          // "steer_left" (settings.ini)
// what a key cap or a pad label shows: arrows for the arrow keys, "LB",
// "L stick ←", "Wheel axis 0 ←" and so on
std::string key_label(const std::string& key);
std::string pad_label(const std::string& pad);
// keys and pad inputs kept for the window and the menus (not bindable)
bool key_reserved(const std::string& key);
bool pad_reserved(const std::string& pad);

// the mouse in play, for a game whose cabinet takes it (ActionSet::mouse):
// on: taken by the player (still on under the pause menu, with nothing
// moved or held there); how far it moved since the last update (the window's
// points, right and down positive); its buttons held now
struct MouseState {
    bool on = false;
    float dx = 0, dy = 0;
    bool left = false, right = false;
};

// every action as read now (indices: the action table above): how far
// pressed (0..1), on (past half), pressed since the last update; dt: seconds
// since it. START (ActionSet::start) is on while the pad's Start is tapped
// or held for it. What a game's own cabinet is given (Controls::cabinet,
// controls.h); here, without SDL, for a game's code that has no window
struct ActionState {
    const float* val;
    const bool* on;
    const bool* pressed;
    float dt;
    MouseState mouse{};
    float steer = 0;   // -1 left .. 1 right, keys eased (ActionSet::left, right; else 0)
};

} // namespace ui
