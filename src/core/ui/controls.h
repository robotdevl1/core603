// The player's controls turned into the cabinet's inputs (SDL side of
// ui/bindings.h): keys, gamepads, and wheels or other joysticks that SDL
// does not know as gamepads. Keeps the 4-speed lever's position (the
// cabinet's H gate holds a gear; shift up / down keys move it) and the
// view. Our code. TECHNICAL.md 9.
#pragma once
#include "settings.h"
#include "../board/model3.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ui {

class Controls {
public:
    explicit Controls(const Settings& s) { rebind(s); }
    ~Controls();
    void rebind(const Settings& s);
    // device added / removed, and the log of raw inputs (M3_LOG_PAD=1)
    void event(const SDL_Event& e);
    // reads everything now and sets the board's inputs (dt: seconds since the last call)
    void update(m3::Inputs& in, float dt);
    // a game's own actions (set_actions): its cabinet, which sets the
    // board's inputs from them (on the main thread, in update); the
    // driving cabinet's own mapping when the table is the default
    std::function<void(const ActionState&, m3::Inputs&)> cabinet;
    // the game is played now (not a menu over it): only then the mouse action
    // (ActionSet::mouse) works and the mouse is read. Before update
    void set_playing(bool on);
    // the window should hold the mouse (hidden, its movement alone). After update
    bool mouse_held() const { return playing && mouse.on; }
    // tests (M3_UI_SCRIPT): keys held by the script, as if on the keyboard (SDL_SCANCODE_COUNT entries)
    const bool* script_keys = nullptr;
    int gear() const { return gear_; }
    // the cabinet's START for a moment (the pad's Start tapped)
    void pulse_start() { start_pulse = 0.15f; }
    // the cabinet's START held until released (the pad's Start on a select screen)
    void hold_start(bool on) { start_hold = on; }
    bool start_held() const { return start_hold; }
    // a race is on (set by the game's thread): the Special action holds START then
    std::atomic<bool> racing{false};
    // the VIEW button (0..3) Change view presses next, where the game tells (it knows the camera in use, and may have
    // two on one button: that one again); -1: the button after the last one pressed here
    std::atomic<int> next_view{-1};
    // a joystick that is not a gamepad (a wheel) moved far from where it
    // rests or a button / hat went down since the last call: its binding
    // name ("jaxis0-", "jaxis2~-" for a pedal, "jbutton5", "jhat0up"), else ""
    std::string joystick_moved();
    // for our screens over the game (the course select), from the last update:
    // the steering of the pads and wheels alone (-1..1, keys apart: they are
    // the menus'), the accelerator just pressed, and START held (any of its
    // bindings: Scud's mirror pick; a tap picks too)
    float wheel_alone() const { return wheel_; }
    // the steering is on a gamepad's left stick (our course select reads it by
    // its place, as Daytona's reads the wheel, rather than stepping by it)
    bool steer_on_left_stick() const {
        return driving_actions() && ((src[STEER_LEFT].kind == Source::PAD_AXIS && src[STEER_LEFT].index == SDL_GAMEPAD_AXIS_LEFTX) ||
               (src[STEER_RIGHT].kind == Source::PAD_AXIS && src[STEER_RIGHT].index == SDL_GAMEPAD_AXIS_LEFTX));
    }
    bool go_pressed() const { return go_; }
    bool start_on() const { return start_on_; }
    // force feedback (ui/force.h): the joystick the steering is bound to (a
    // wheel; a gamepad's own when steering is on a pad's axis), else null;
    // and the gamepads open now
    SDL_Joystick* steer_device() const;
    const std::vector<SDL_Gamepad*>& gamepads() const { return pads; }

private:
    float wheel_ = 0;
    bool go_ = false, start_on_ = false;
    struct Source {
        enum Kind { NONE, PAD_BUTTON, PAD_AXIS, PAD_TRIGGER, J_BUTTON, J_HAT, J_AXIS_HALF, J_AXIS_FULL } kind = NONE;
        int index = 0;        // button / axis / hat
        float sign = 1;       // axes: which half, or which end is "pressed"
        uint8_t hat = 0;      // hats: SDL_HAT_UP...
        std::string device;   // joysticks: only the one of this name ("jaxis0+@NAME"); empty: any
    };
    std::vector<SDL_Scancode> key;       // by action (the table, bindings.h)
    std::vector<Source> src;
    float dead = 0.15f, steer_rate = 3;
    float wheel_dead = 0.0f, wheel_range = 1.0f;   // wheels (joystick half axes): dead zone; full lock at this part of the turn
    std::vector<SDL_Gamepad*> pads;
    std::vector<SDL_Joystick*> sticks;   // the joysticks that are not gamepads
    float steer_keys = 0;                // eased keyboard steering, -1..1
    // by action: on at the last update; update's reads (kept: no allocation per frame)
    std::unique_ptr<bool[]> was, on_, pressed_;
    std::vector<float> val_;
    int gear_ = 1;                       // 1..4
    int view = 2;                        // 0..3: VIEW1..4 (the game starts on VIEW3)
    int change_view = 2;                 // the one Change view chose, held while its key is
    float start_pulse = 0;
    bool start_hold = false;
    bool playing = false;
    MouseState mouse;
    struct Rest { std::vector<float> axis; std::vector<bool> button; std::vector<uint8_t> hat; };
    std::map<SDL_JoystickID, Rest> rest;   // joystick_moved: the last state seen, axes where they rest
    float value(int a, const bool* kb) const;   // kb null: the controllers alone
    float steering(int left, int right, const bool* kb, float dt);   // -1..1, keys eased; sets wheel_
    void open(SDL_JoystickID id);
};

// prints the controllers connected now (cab603 --controllers)
void list_controllers();

} // namespace ui
