// The player's controls -> the cabinet's inputs (see controls.h).
#include "controls.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ui {

namespace {
// Daytona 2's IN2 (active low; read from the arcade's INPUT TEST,
// TECHNICAL.md 9): VIEW1..4 = bits 0..3; the shift lever's H gate on four
// bits: 0x10 left column, 0x20 right column, 0x40 the upper row (0x80 is
// not read). Gear 1 = left up, 2 = right up, 3 = left down, 4 = right down.
constexpr uint8_t GEAR_BITS[5] = {0x00, 0x50, 0x60, 0x10, 0x20};
}

Controls::~Controls() {
    for (SDL_Gamepad* g : pads) SDL_CloseGamepad(g);
    for (SDL_Joystick* j : sticks) SDL_CloseJoystick(j);
}

void Controls::rebind(const Settings& s) {
    dead = float(s.dead_zone) / 100.0f;
    wheel_dead = float(s.wheel_dead_zone) / 100.0f;
    wheel_range = float(s.wheel_range) / 100.0f;
    steer_rate = float(s.steer_speed);
    const size_t n = size_t(action_count());
    key.assign(n, SDL_SCANCODE_UNKNOWN);
    src.assign(n, Source());
    if (val_.size() != n) {   // (the table is fixed at start-up: made once)
        val_.assign(n, 0.0f);
        was.reset(new bool[n]());
        on_.reset(new bool[n]());
        pressed_.reset(new bool[n]());
    }
    for (int a = 0; a < int(n); a++) {
        key[a] = SDL_SCANCODE_UNKNOWN;
        if (!s.bind[a].key.empty()) {
            SDL_Keycode k = SDL_GetKeyFromName(s.bind[a].key.c_str());
            if (k != SDLK_UNKNOWN) key[a] = SDL_GetScancodeFromKey(k, nullptr);
            else fprintf(stderr, "controls: no key called \"%s\" (%s)\n", s.bind[a].key.c_str(), action_key(a));
        }
        Source p;
        std::string t = s.bind[a].pad;
        if (size_t at = t.find('@'); at != std::string::npos) { p.device = t.substr(at + 1); t.resize(at); }
        if (!t.empty()) {
            int n = 0;
            char tail[16] = {};
            if (sscanf(t.c_str(), "jbutton%d", &n) == 1) { p.kind = Source::J_BUTTON; p.index = n; }
            else if (sscanf(t.c_str(), "jhat%d%15s", &n, tail) == 2) {
                p.kind = Source::J_HAT; p.index = n;
                p.hat = !strcmp(tail, "up") ? SDL_HAT_UP : !strcmp(tail, "down") ? SDL_HAT_DOWN
                      : !strcmp(tail, "left") ? SDL_HAT_LEFT : SDL_HAT_RIGHT;
            } else if (sscanf(t.c_str(), "jaxis%d%15s", &n, tail) == 2) {
                p.index = n;
                p.kind = tail[0] == '~' ? Source::J_AXIS_FULL : Source::J_AXIS_HALF;
                p.sign = strchr(tail, '-') ? -1.0f : 1.0f;
            } else if (t.back() == '+' || t.back() == '-') {
                p.kind = Source::PAD_AXIS;
                p.index = SDL_GetGamepadAxisFromString(t.substr(0, t.size() - 1).c_str());
                p.sign = t.back() == '-' ? -1.0f : 1.0f;
            } else if ((p.index = SDL_GetGamepadButtonFromString(t.c_str())) >= 0) p.kind = Source::PAD_BUTTON;
            else if ((p.index = SDL_GetGamepadAxisFromString(t.c_str())) >= 0) p.kind = Source::PAD_TRIGGER;
            if (p.kind == Source::NONE || p.index < 0) {
                fprintf(stderr, "controls: unknown controller input \"%s\" (%s)\n", t.c_str(), action_key(a));
                p = Source();
            }
        }
        src[a] = p;
    }
}

void Controls::open(SDL_JoystickID id) {
    if (SDL_IsGamepad(id)) {
        if (SDL_Gamepad* g = SDL_OpenGamepad(id)) { pads.push_back(g); printf("controller: %s (gamepad)\n", SDL_GetGamepadName(g)); }
    } else if (SDL_Joystick* j = SDL_OpenJoystick(id)) {
        sticks.push_back(j);
        printf("controller: %s (joystick: %d axes, %d buttons, %d hats)\n", SDL_GetJoystickName(j),
               SDL_GetNumJoystickAxes(j), SDL_GetNumJoystickButtons(j), SDL_GetNumJoystickHats(j));
    }
}

void Controls::set_playing(bool on) {
    playing = on;
    if (!on) mouse = MouseState{mouse.on};   // nothing moved or held under a menu
}

void Controls::event(const SDL_Event& e) {
    static const bool log = getenv("M3_LOG_PAD") != nullptr;
    switch (e.type) {
    case SDL_EVENT_MOUSE_MOTION:
        if (mouse_held()) { mouse.dx += e.motion.xrel; mouse.dy += e.motion.yrel; }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: {
        const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && mouse_held();
        if (e.button.button == SDL_BUTTON_LEFT) mouse.left = down;
        else if (e.button.button == SDL_BUTTON_RIGHT) mouse.right = down;
        break;
    }
    case SDL_EVENT_JOYSTICK_ADDED: open(e.jdevice.which); break;
    case SDL_EVENT_JOYSTICK_REMOVED:
        for (auto it = pads.begin(); it != pads.end(); ++it)
            if (SDL_GetGamepadID(*it) == e.jdevice.which) { SDL_CloseGamepad(*it); pads.erase(it); break; }
        for (auto it = sticks.begin(); it != sticks.end(); ++it)
            if (SDL_GetJoystickID(*it) == e.jdevice.which) { SDL_CloseJoystick(*it); sticks.erase(it); break; }
        break;
    // the raw inputs, to find a wheel's numbers for settings.ini
    case SDL_EVENT_JOYSTICK_AXIS_MOTION:
        if (log && std::abs(e.jaxis.value) > 8000) printf("joystick %u: jaxis%d %+d\n", unsigned(e.jaxis.which), e.jaxis.axis, e.jaxis.value);
        break;
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        if (log) printf("joystick %u: jbutton%d\n", unsigned(e.jbutton.which), e.jbutton.button);
        break;
    case SDL_EVENT_JOYSTICK_HAT_MOTION:
        if (log) printf("joystick %u: jhat%d %d\n", unsigned(e.jhat.which), e.jhat.hat, e.jhat.value);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (log) printf("gamepad: %s\n", SDL_GetGamepadStringForButton(SDL_GamepadButton(e.gbutton.button)));
        break;
    }
}

// how far an action is pressed, 0..1: keys are all or nothing; sticks
// count from outside the dead zone, wheel axes (joysticks SDL does not map
// as gamepads) from outside the wheel's, steering reaching 1 at the wheel's
// range; triggers and whole axes (pedals) from a small one
float Controls::value(int a, const bool* kb) const {
    float v = 0;
    if (kb && key[a] != SDL_SCANCODE_UNKNOWN && kb[key[a]]) v = 1;
    const Source& p = src[a];
    auto half = [&](float x, float dz) { return std::clamp((x - dz) / (1.0f - dz), 0.0f, 1.0f); };
    switch (p.kind) {
    case Source::NONE: break;
    case Source::PAD_BUTTON:
        for (SDL_Gamepad* g : pads) if (SDL_GetGamepadButton(g, SDL_GamepadButton(p.index))) v = 1;
        break;
    case Source::PAD_AXIS:
        for (SDL_Gamepad* g : pads) v = std::max(v, half(float(SDL_GetGamepadAxis(g, SDL_GamepadAxis(p.index))) / 32767.0f * p.sign, dead));
        break;
    case Source::PAD_TRIGGER:
        for (SDL_Gamepad* g : pads) v = std::max(v, half(float(SDL_GetGamepadAxis(g, SDL_GamepadAxis(p.index))) / 32767.0f, 0.03f));
        break;
    default:
        for (SDL_Joystick* j : sticks) {
            if (!p.device.empty()) {   // bound on one device: others (a keyboard's joystick part, say) not read
                const char* name = SDL_GetJoystickName(j);
                if (!name || p.device != name) continue;
            }
            if (p.kind == Source::J_BUTTON) { if (SDL_GetJoystickButton(j, p.index)) v = 1; }
            else if (p.kind == Source::J_HAT) { if (SDL_GetJoystickHat(j, p.index) & p.hat) v = 1; }
            else {
                if (p.index >= SDL_GetNumJoystickAxes(j)) continue;
                float x = float(SDL_GetJoystickAxis(j, p.index)) / 32767.0f;
                if (p.kind == Source::J_AXIS_HALF) {
                    const bool steer = actions().actions[size_t(a)].steer;
                    v = std::max(v, std::min(1.0f, half(x * p.sign, wheel_dead) / (steer ? wheel_range : 1.0f)));
                }
                else v = std::max(v, half((1.0f + x * p.sign) * 0.5f, 0.03f));
            }
        }
    }
    return v;
}

// steering: keys eased (a tap is not a full turn), sticks and wheels as they are
float Controls::steering(int left, int right, const bool* kb, float dt) {
    auto keys_only = [&](int a) { return key[a] != SDL_SCANCODE_UNKNOWN && kb[key[a]] ? 1.0f : 0.0f; };
    const float target = keys_only(right) - keys_only(left);
    const float rate = target == 0 ? steer_rate * 2 : steer_rate;
    if (steer_keys < target) steer_keys = std::min(target, steer_keys + rate * dt);
    else if (steer_keys > target) steer_keys = std::max(target, steer_keys - rate * dt);
    wheel_ = std::clamp(value(right, nullptr) - value(left, nullptr), -1.0f, 1.0f);
    return std::clamp(steer_keys + wheel_, -1.0f, 1.0f);
}

void Controls::update(m3::Inputs& in, float dt) {
    const bool* kb = SDL_GetKeyboardState(nullptr);
    static bool merged[SDL_SCANCODE_COUNT];
    if (script_keys) {
        for (int i = 0; i < SDL_SCANCODE_COUNT; i++) merged[i] = kb[i] || script_keys[i];
        kb = merged;
    }
    float* val = val_.data();
    bool* on = on_.get();
    bool* pressed = pressed_.get();
    for (int a = 0; a < int(val_.size()); a++) {
        val[a] = value(a, kb);
        on[a] = val[a] > 0.5f;
        pressed[a] = on[a] && !was[a];
        was[a] = on[a];
    }
    if (!driving_actions()) {   // a game's own actions: its cabinet
        const int st = actions().start;
        wheel_ = 0;
        const float steer = actions().wheel() ? steering(actions().left, actions().right, kb, dt) : 0.0f;
        go_ = false;
        start_on_ = st >= 0 && on[st];
        if (start_pulse > 0) { start_pulse -= dt; if (st >= 0) on[st] = true; }
        if (start_hold && st >= 0) on[st] = true;
        if (const int m = actions().mouse; m >= 0 && playing && pressed[m]) mouse = MouseState{!mouse.on};
        if (cabinet) cabinet(ActionState{val, on, pressed, dt, mouse, steer}, in);
        mouse.dx = mouse.dy = 0;
        return;
    }

    const float steer = steering(STEER_LEFT, STEER_RIGHT, kb, dt);
    go_ = pressed[ACCEL];
    start_on_ = on[START];
    in.analog[0] = uint8_t(std::clamp(int(std::lround(128 + steer * 127)), 0, 255));
    in.analog[1] = uint8_t(std::lround(val[ACCEL] * 255));
    in.analog[2] = uint8_t(std::lround(val[BRAKE] * 255));

    // the lever: up / down a gear, or straight into one
    if (pressed[SHIFT_UP]) gear_ = std::min(4, gear_ + 1);
    if (pressed[SHIFT_DOWN]) gear_ = std::max(1, gear_ - 1);
    for (int g = 0; g < 4; g++) if (pressed[GEAR1 + g]) gear_ = g + 1;
    {   // M3_LOG_PAD: what the cabinet gets, when it changes (steer 0x80 the middle)
        static const bool log = getenv("M3_LOG_PAD") != nullptr;
        static int last = -1;
        const int now = in.analog[0] | in.analog[1] << 8 | in.analog[2] << 16 | gear_ << 24;
        if (log && now != last) {
            printf("cabinet: steer %02x gas %02x brake %02x gear %d\n", in.analog[0], in.analog[1], in.analog[2], gear_);
            fflush(stdout);
            last = now;
        }
    }

    // the view: the four buttons, each held while its key is, several at once as on the
    // cabinet (the games have views on chords); Change view holds the one it chose
    if (pressed[VIEW_CHANGE]) { const int n = next_view; view = change_view = n >= 0 ? n & 3 : (view + 1) & 3; }
    uint8_t views = on[VIEW_CHANGE] ? uint8_t(1u << change_view) : uint8_t(0);
    for (int v = 0; v < 4; v++) {
        if (pressed[VIEW1 + v]) view = v;
        if (on[VIEW1 + v]) views |= uint8_t(1u << v);
    }

    if (start_pulse > 0) { start_pulse -= dt; on[START] = true; }
    if (start_hold) on[START] = true;
    if (on[SPECIAL] && racing) on[START] = true;   // the specials' button: START held, in a race only
    in.in0 = 0xff;
    if (on[COIN]) in.in0 &= ~0x01;
    if (on[TEST]) in.in0 &= ~0x04;
    if (on[SERVICE]) in.in0 &= ~0x08;
    if (on[START]) in.in0 &= ~0x10;
    in.in2 = uint8_t(~GEAR_BITS[gear_]);
    in.in2 &= uint8_t(~views);
}

std::string Controls::joystick_moved() {
    std::string got;
    for (SDL_Joystick* j : sticks) {
        Rest& r = rest[SDL_GetJoystickID(j)];
        int na = SDL_GetNumJoystickAxes(j), nb = SDL_GetNumJoystickButtons(j), nh = SDL_GetNumJoystickHats(j);
        bool first = r.axis.empty() && r.button.empty() && r.hat.empty();
        r.axis.resize(size_t(std::max(na, 0)), 0.0f);
        r.button.resize(size_t(std::max(nb, 0)), false);
        r.hat.resize(size_t(std::max(nh, 0)), 0);
        char b[32];
        for (int i = 0; i < na; i++) {
            float v = float(SDL_GetJoystickAxis(j, i)) / 32767.0f;
            if (first) { r.axis[size_t(i)] = v; continue; }   // where it rests
            float at = r.axis[size_t(i)];
            if (got.empty() && std::fabs(v - at) > 0.6f) {
                // resting at an end: a pedal (the whole axis); else half of it from the middle
                if (at < -0.7f) snprintf(b, sizeof b, "jaxis%d~+", i);
                else if (at > 0.7f) snprintf(b, sizeof b, "jaxis%d~-", i);
                else snprintf(b, sizeof b, "jaxis%d%c", i, v < at ? '-' : '+');
                got = b;
            }
        }
        for (int i = 0; i < nb; i++) {
            bool d = SDL_GetJoystickButton(j, i);
            if (!first && d && !r.button[size_t(i)] && got.empty()) { snprintf(b, sizeof b, "jbutton%d", i); got = b; }
            r.button[size_t(i)] = d;
        }
        for (int i = 0; i < nh; i++) {
            uint8_t h = SDL_GetJoystickHat(j, i);
            uint8_t fresh = uint8_t(h & ~r.hat[size_t(i)]);
            if (!first && fresh && got.empty()) {
                snprintf(b, sizeof b, "jhat%d%s", i, (fresh & SDL_HAT_UP) ? "up" : (fresh & SDL_HAT_DOWN) ? "down" : (fresh & SDL_HAT_LEFT) ? "left" : "right");
                got = b;
            }
            r.hat[size_t(i)] = h;
        }
        if (!got.empty() && got.find('@') == std::string::npos) {   // the device it came from
            const char* name = SDL_GetJoystickName(j);
            if (name && *name) got += std::string("@") + name;
        }
    }
    return got;
}

SDL_Joystick* Controls::steer_device() const {
    for (int a = 0; a < int(src.size()); a++) {
        if (!actions().actions[size_t(a)].steer) continue;
        const Source& p = src[size_t(a)];
        if (p.kind == Source::J_AXIS_HALF || p.kind == Source::J_AXIS_FULL) {
            for (SDL_Joystick* j : sticks) {
                const char* name = SDL_GetJoystickName(j);
                if (!p.device.empty() && (!name || p.device != name)) continue;
                if (p.index < SDL_GetNumJoystickAxes(j)) return j;
            }
        } else if (p.kind == Source::PAD_AXIS && !pads.empty()) {
            return SDL_GetGamepadJoystick(pads.front());
        }
    }
    return nullptr;
}

void list_controllers() {
    int n = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&n);
    if (n == 0) printf("no controllers\n");
    for (int i = 0; i < n; i++) {
        if (SDL_IsGamepad(ids[i])) printf("%s: gamepad (pad_ names: a, leftx-, righttrigger...)\n", SDL_GetGamepadNameForID(ids[i]));
        else if (SDL_Joystick* j = SDL_OpenJoystick(ids[i])) {
            printf("%s: joystick, %d axes (jaxis0..), %d buttons (jbutton0..), %d hats; "
                   "M3_LOG_PAD=1 ./cab603 prints each one as it moves\n", SDL_GetJoystickName(j),
                   SDL_GetNumJoystickAxes(j), SDL_GetNumJoystickButtons(j), SDL_GetNumJoystickHats(j));
            SDL_CloseJoystick(j);
        }
    }
    SDL_free(ids);
}

} // namespace ui
