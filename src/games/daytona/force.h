// SPDX-License-Identifier: MIT
// Copyright (c) 2026 robotdevl1
//
// Force feedback: the drive board's motor (m3::DriveBoard::Motor, decoded
// from the board's own program: TECHNICAL 9c3) out to the player. The
// device the steering is bound to, when SDL can push it (a wheel), gets a
// constant force each frame (the program's torque x its gain x our
// strength), a spring while the driver's own centring is on, and a sine
// for the shaker. Gamepads rumble: the low motor from the shaker, the high
// one from the jolts. Our code. TECHNICAL 9c4.
#pragma once
#include "../../core/board/drive_board.h"
#include <SDL3/SDL.h>
#include <vector>

namespace ui {

class Force {
public:
    ~Force() { close(); }
    // strength 0 (off) .. 100 percent; rumble: pads too; reverse: the wheel's
    // pushes the other way (a wheel that reads SDL's direction the other way)
    void set(int strength_pct, bool rumble, bool reverse);
    // each frame of the window. wheel: Controls::steer_device(); live: the
    // game shown and running (anything else stops every effect)
    void update(SDL_Joystick* wheel, const std::vector<SDL_Gamepad*>& pads,
                const m3::DriveBoard::Motor& m, bool live);
    // a device going away (SDL_EVENT_JOYSTICK_REMOVED)
    void removed(SDL_JoystickID id);
    void close();
    // what the wheel last took (tests, M3_LOG_FORCE=1 prints it when it changes)
    float level = 0, spring = 0, shake = 0;

private:
    float strength = 0.7f;
    bool rumble_on = true, reverse = false;
    SDL_Haptic* hap = nullptr;
    SDL_JoystickID hap_of = 0;
    bool tried = false;             // opening hap_of failed: not again until it changes
    uint32_t features = 0;
    int e_const = -1, e_spring = -1, e_sine = -1;
    bool running = false;
    Uint64 started = 0;             // when the effects were last run (they are finite: force.cpp)
    float rumble_lo = 0, rumble_hi = 0;
    bool rumbling = false;
    void open(SDL_Joystick* j);
    void stop();
    void push(const m3::DriveBoard::Motor& m);
    void rumble(const std::vector<SDL_Gamepad*>& pads, SDL_Joystick* wheel, const m3::DriveBoard::Motor& m, bool live);
};

} // namespace ui
