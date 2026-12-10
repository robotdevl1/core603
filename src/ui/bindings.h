// The player's controls: for each of the cabinet's inputs one keyboard key
// and one controller input, kept in save/settings.ini. Stored as SDL's own
// names (key names such as "Left" or "Right Shift"; gamepad strings such as
// "a", "leftx-", "righttrigger"; for wheels and other joysticks that are
// not gamepads "jbutton3", "jaxis0-", "jaxis2~-", "jhat0up") so this part
// needs no SDL; ui/controls.cpp turns them into reads. Our code.
// TECHNICAL.md 9.
#pragma once
#include <string>

namespace ui {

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

struct Bindings {
    Binding b[ACTION_COUNT];
    Bindings();                         // the defaults
    Binding& operator[](int a) { return b[a]; }
    const Binding& operator[](int a) const { return b[a]; }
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

} // namespace ui
