// The player's controls (see bindings.h).
#include "bindings.h"
#include <cstdio>
#include <cstring>

namespace ui {

namespace {
struct Def { const char* label; const char* id; const char* key; const char* pad; };
// the defaults: arrows drive, A / Z move the 4-speed lever up and down a
// gear, V changes the view; on a pad the left stick steers, the triggers
// are the pedals, the shoulders shift, Y changes the view, X is Special (the
// cabinet's START held, in a race only: SB's special cars' actions)
const Def DEFS[ACTION_COUNT] = {
    {"Steer left", "steer_left", "Left", "leftx-"},
    {"Steer right", "steer_right", "Right", "leftx+"},
    {"Accelerate", "accel", "Up", "righttrigger"},
    {"Brake", "brake", "Down", "lefttrigger"},
    {"Shift up", "shift_up", "A", "rightshoulder"},
    {"Shift down", "shift_down", "Z", "leftshoulder"},
    {"Gear 1", "gear1", "", ""},
    {"Gear 2", "gear2", "", ""},
    {"Gear 3", "gear3", "", ""},
    {"Gear 4", "gear4", "", ""},
    {"Change view", "view", "V", "y"},
    {"View 1 (bumper)", "view1", "F5", ""},
    {"View 2 (bonnet)", "view2", "F6", ""},
    {"View 3 (behind)", "view3", "F7", ""},
    {"View 4 (far behind)", "view4", "F8", ""},
    {"Start", "start", "1", ""},
    {"Special (SB's special cars)", "special", "", "x"},
    {"Insert a coin", "coin", "5", "back"},
    {"Test (the arcade's menu)", "test", "F2", ""},
    {"Service", "service", "F3", ""},
};
}

Bindings::Bindings() {
    for (int a = 0; a < ACTION_COUNT; a++) { b[a].key = DEFS[a].key; b[a].pad = DEFS[a].pad; }
}

const char* action_label(int a) { return a >= 0 && a < ACTION_COUNT ? DEFS[a].label : ""; }
const char* action_key(int a) { return a >= 0 && a < ACTION_COUNT ? DEFS[a].id : ""; }

std::string key_label(const std::string& key) {
    if (key.empty()) return "—";
    if (key == "Left") return "←";
    if (key == "Right") return "→";
    if (key == "Up") return "↑";
    if (key == "Down") return "↓";
    return key;
}

std::string pad_label(const std::string& bound) {
    if (bound.empty()) return "—";
    const std::string pad = bound.substr(0, bound.find('@'));   // "jaxis0+@DEVICE": the device not shown
    struct N { const char* id; const char* label; };
    static const N names[] = {
        {"a", "A"}, {"b", "B"}, {"x", "X"}, {"y", "Y"}, {"back", "Back"}, {"guide", "Guide"}, {"start", "Start"},
        {"leftstick", "L3"}, {"rightstick", "R3"}, {"leftshoulder", "LB"}, {"rightshoulder", "RB"},
        {"dpup", "D-pad ↑"}, {"dpdown", "D-pad ↓"}, {"dpleft", "D-pad ←"}, {"dpright", "D-pad →"},
        {"misc1", "Misc"}, {"touchpad", "Touchpad"},
        {"paddle1", "Paddle 1"}, {"paddle2", "Paddle 2"}, {"paddle3", "Paddle 3"}, {"paddle4", "Paddle 4"},
        {"lefttrigger", "LT"}, {"righttrigger", "RT"},
        {"leftx-", "L stick ←"}, {"leftx+", "L stick →"}, {"lefty-", "L stick ↑"}, {"lefty+", "L stick ↓"},
        {"rightx-", "R stick ←"}, {"rightx+", "R stick →"}, {"righty-", "R stick ↑"}, {"righty+", "R stick ↓"},
    };
    for (const N& n : names) if (pad == n.id) return n.label;
    // wheels and other joysticks
    int n = 0;
    char tail[16] = {};
    if (sscanf(pad.c_str(), "jbutton%d", &n) == 1) return "Button " + std::to_string(n);
    if (sscanf(pad.c_str(), "jhat%d%15s", &n, tail) == 2) return "Hat " + std::string(tail);
    if (sscanf(pad.c_str(), "jaxis%d%15s", &n, tail) == 2) {
        bool whole = tail[0] == '~', minus = strchr(tail, '-') != nullptr;
        return "Axis " + std::to_string(n) + (whole ? " pedal" : (minus ? " -" : " +"));   // the font has no minus sign or arrows to a bar
    }
    return pad;
}

bool pad_reserved(const std::string& pad) { return pad == "start"; }

bool key_reserved(const std::string& key) {
    return key == "Escape" || key == "F9" || key == "F11" || key == "F12";
}

} // namespace ui
