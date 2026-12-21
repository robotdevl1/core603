// The player's controls (see bindings.h).
#include "bindings.h"
#include <cstdio>
#include <cstring>

namespace ui {

namespace {
// the defaults: arrows drive, A / Z move the 4-speed lever up and down a
// gear, V changes the view; on a pad the left stick steers, the triggers
// are the pedals, the shoulders shift, Y changes the view, X is Special (the
// cabinet's START held, in a race only: SB's special cars' actions)
enum { DRIVING, LEVER, VIEW, CABINET };
ActionSet driving() {
    ActionSet s;
    s.sections = {"Driving", "4-speed lever (MANUAL-4)", "View", "Cabinet"};
    s.start = START;
    s.actions = {
        {"steer_left", "Steer left", "Left", "leftx-", DRIVING, true},
        {"steer_right", "Steer right", "Right", "leftx+", DRIVING, true},
        {"accel", "Accelerate", "Up", "righttrigger", DRIVING},
        {"brake", "Brake", "Down", "lefttrigger", DRIVING},
        {"shift_up", "Shift up", "A", "rightshoulder", LEVER},
        {"shift_down", "Shift down", "Z", "leftshoulder", LEVER},
        {"gear1", "Gear 1", "", "", LEVER},
        {"gear2", "Gear 2", "", "", LEVER},
        {"gear3", "Gear 3", "", "", LEVER},
        {"gear4", "Gear 4", "", "", LEVER},
        {"view", "Change view", "V", "y", VIEW},
        {"view1", "View 1 (bumper)", "F5", "", VIEW},
        {"view2", "View 2 (bonnet)", "F6", "", VIEW},
        {"view3", "View 3 (behind)", "F7", "", VIEW},
        {"view4", "View 4 (far behind)", "F8", "", VIEW},
        {"start", "Start", "1", "", CABINET},
        {"special", "Special (SB's special cars)", "", "x", CABINET},
        {"coin", "Insert a coin", "5", "back", CABINET},
        {"test", "Test (the arcade's menu)", "F2", "", CABINET},
        {"service", "Service", "F3", "", CABINET},
    };
    return s;
}
ActionSet table = driving();
bool is_driving = true;
}

void set_actions(const ActionSet& set) { table = set; is_driving = false; }
const ActionSet& actions() { return table; }
bool driving_actions() { return is_driving; }

Bindings::Bindings() {
    for (const ActionDef& d : table.actions) b.push_back({d.key, d.pad});
}

const char* action_label(int a) { return a >= 0 && a < action_count() ? table.actions[size_t(a)].label : ""; }
const char* action_key(int a) { return a >= 0 && a < action_count() ? table.actions[size_t(a)].id : ""; }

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
