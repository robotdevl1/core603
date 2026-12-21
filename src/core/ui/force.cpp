// SPDX-License-Identifier: MIT
// Copyright (c) 2026 robotdevl1
// Force feedback out to wheels and pads (see force.h; TECHNICAL 9c4).
#include "force.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ui {

namespace {
bool logging() { static const bool l = getenv("M3_LOG_FORCE") != nullptr; return l; }
Sint16 s16(float v) { return Sint16(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f)); }
// Effects are long but finite, and run again before they end. SDL sends
// SDL_HAPTIC_INFINITY to Linux as a length of 0. Linux's software-timed
// wheels (ff-memless: Logitech) take 0 as "for ever", but the iforce driver
// (Guillemot, Logitech WingMan Force, Microsoft's I-Force wheels) passes it
// to the wheel as 0 ms, and nothing is felt. SDL clamps a length to 32767 ms.
// TECHNICAL 9c7.
constexpr Uint32 kLength = 30000;
constexpr Uint64 kRerun = 20000;
}

void Force::set(int strength_pct, bool rumble, bool rev) {
    strength = float(std::clamp(strength_pct, 0, 100)) / 100.0f;
    rumble_on = rumble;
    reverse = rev;
}

void Force::close() {
    if (hap) {
        stop();
        SDL_CloseHaptic(hap);
    }
    hap = nullptr;
    e_const = e_spring = e_sine = -1;
    features = 0;
    running = false;
    level = spring = shake = 0;
}

void Force::removed(SDL_JoystickID id) {
    if (id != hap_of) return;
    close();
    hap_of = 0;
    tried = false;
}

// the wheel's haptic device and its three effects, made once and then updated
void Force::open(SDL_Joystick* j) {
    const SDL_JoystickID id = SDL_GetJoystickID(j);
    if (id == hap_of && (hap || tried)) return;
    close();
    hap_of = id;
    tried = true;
    if (!SDL_IsJoystickHaptic(j) || !(hap = SDL_OpenHapticFromJoystick(j))) {
        if (logging()) printf("force: %s has no force feedback\n", SDL_GetJoystickName(j));
        return;
    }
    features = SDL_GetHapticFeatures(hap);
    if (!(features & SDL_HAPTIC_CONSTANT)) {   // a pad's rumble only: SDL_RumbleGamepad's
        if (logging()) printf("force: %s has no constant force (features %08x)\n", SDL_GetJoystickName(j), unsigned(features));
        SDL_CloseHaptic(hap);
        hap = nullptr;
        return;
    }
    if (features & SDL_HAPTIC_GAIN) SDL_SetHapticGain(hap, 100);
    SDL_HapticEffect e;
    SDL_zero(e);
    e.type = SDL_HAPTIC_CONSTANT;
    e.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
    e.constant.length = kLength;
    e_const = SDL_CreateHapticEffect(hap, &e);
    if (features & SDL_HAPTIC_SPRING) {
        SDL_zero(e);
        e.type = SDL_HAPTIC_SPRING;
        e.condition.direction.type = SDL_HAPTIC_STEERING_AXIS;
        e.condition.length = kLength;
        e.condition.right_sat[0] = e.condition.left_sat[0] = 0xffff;
        e_spring = SDL_CreateHapticEffect(hap, &e);
    }
    if (features & SDL_HAPTIC_SINE) {
        SDL_zero(e);
        e.type = SDL_HAPTIC_SINE;
        e.periodic.direction.type = SDL_HAPTIC_STEERING_AXIS;
        e.periodic.length = kLength;
        e.periodic.period = 55;
        e_sine = SDL_CreateHapticEffect(hap, &e);
    }
    if (logging())
        printf("force: %s: constant %d spring %d sine %d (features %08x)\n", SDL_GetJoystickName(j),
               e_const, e_spring, e_sine, unsigned(features));
    if (e_const < 0) close();
}

void Force::stop() {
    if (hap && running) {
        SDL_StopHapticEffects(hap);
        if (logging()) printf("force: stopped\n");
    }
    running = false;
    level = spring = shake = 0;
}

void Force::push(const m3::DriveBoard::Motor& m) {
    const float k = m.on ? m.gain * strength : 0.0f;
    const float dir = reverse ? -1.0f : 1.0f;
    // the torque: + pushes right (TECHNICAL 9c3); SDL's steering axis: a
    // positive level pushes right (TECHNICAL 9c4)
    const float lv = std::clamp(m.torque * k, -1.0f, 1.0f) * dir;
    const float sp = m.centring * k;
    const float sh = std::min(1.0f, m.vibration * k * 0.5f);
    const Uint64 now = SDL_GetTicks();
    // the finite lengths (kLength): every effect playing starts again in time
    const bool rerun = running && now - started >= kRerun;
    if (!running || rerun) started = now;
    // A value is kept only once the device took it: the iforce driver refuses
    // an update (EAGAIN) until the wheel has answered the last one, so a
    // refused one is sent again next frame. TECHNICAL 9c7.
    const float was_level = level, was_spring = spring, was_shake = shake;
    SDL_HapticEffect e;
    if (!running || std::abs(lv - level) >= 1.0f / 256) {
        SDL_zero(e);
        e.type = SDL_HAPTIC_CONSTANT;
        e.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
        e.constant.length = kLength;
        e.constant.level = s16(lv);
        if (SDL_UpdateHapticEffect(hap, e_const, &e)) level = lv;
        else if (logging()) printf("force: constant not taken (%s): again\n", SDL_GetError());
    }
    if (!running || rerun) SDL_RunHapticEffect(hap, e_const, 1);
    if (e_spring >= 0) {
        if (!running || std::abs(sp - spring) >= 1.0f / 256) {
            SDL_zero(e);
            e.type = SDL_HAPTIC_SPRING;
            e.condition.direction.type = SDL_HAPTIC_STEERING_AXIS;
            e.condition.length = kLength;
            e.condition.right_sat[0] = e.condition.left_sat[0] = 0xffff;
            e.condition.right_coeff[0] = e.condition.left_coeff[0] = s16(sp);
            if (SDL_UpdateHapticEffect(hap, e_spring, &e)) spring = sp;
        }
        if (sp > 0 && (!running || rerun || was_spring == 0)) SDL_RunHapticEffect(hap, e_spring, 1);
        else if (sp == 0 && was_spring > 0) SDL_StopHapticEffect(hap, e_spring);
    }
    if (e_sine >= 0) {
        if (!running || std::abs(sh - shake) >= 1.0f / 256) {
            SDL_zero(e);
            e.type = SDL_HAPTIC_SINE;
            e.periodic.direction.type = SDL_HAPTIC_STEERING_AXIS;
            e.periodic.length = kLength;
            e.periodic.period = Uint16(m.vib_hz > 0 ? std::lround(1000.0f / m.vib_hz) : 55);
            e.periodic.magnitude = s16(sh);
            if (SDL_UpdateHapticEffect(hap, e_sine, &e)) shake = sh;
        }
        if (sh > 0 && (!running || rerun || was_shake == 0)) SDL_RunHapticEffect(hap, e_sine, 1);
        else if (sh == 0 && was_shake > 0) SDL_StopHapticEffect(hap, e_sine);
    }
    if (!running && (features & SDL_HAPTIC_AUTOCENTER)) SDL_SetHapticAutocenter(hap, 0);   // the program's spring instead
    if (logging() && (!running || std::abs(level - was_level) >= 0.05f || spring != was_spring || shake != was_shake))
        printf("force: level %+.2f spring %.2f shake %.2f\n", level, spring, shake);
    running = true;
}

// pads: the low (heavy) motor from the shaker, the high one from the jolts
// (a frame's strongest torque far from its mean: 0x58-0x5F / 0x68-0x6F)
void Force::rumble(const std::vector<SDL_Gamepad*>& pads, SDL_Joystick* wheel, const m3::DriveBoard::Motor& m, bool live) {
    float lo = 0, hi = 0;
    if (live && rumble_on && m.on) {
        lo = std::min(1.0f, m.vibration * strength);
        hi = std::min(1.0f, 2.0f * std::abs(m.peak - m.torque) * m.gain * strength);
    }
    if (lo == 0 && hi == 0 && !rumbling) return;
    for (SDL_Gamepad* g : pads) {
        if (hap && SDL_GetGamepadJoystick(g) == wheel) continue;   // a wheel SDL maps as a gamepad: its force instead
        SDL_RumbleGamepad(g, Uint16(lo * 65535), Uint16(hi * 65535), 100);
    }
    if (logging() && (std::abs(lo - rumble_lo) >= 0.05f || std::abs(hi - rumble_hi) >= 0.05f || (lo == 0 && hi == 0)))
        printf("force: rumble %.2f %.2f\n", lo, hi);
    rumble_lo = lo; rumble_hi = hi;
    rumbling = lo > 0 || hi > 0;
}

void Force::update(SDL_Joystick* wheel, const std::vector<SDL_Gamepad*>& pads,
                   const m3::DriveBoard::Motor& m, bool live) {
    live = live && strength > 0;
    if (wheel) open(wheel);
    else if (hap) { close(); hap_of = 0; tried = false; }
    if (hap) {
        if (live) push(m);
        else stop();
    }
    rumble(pads, wheel, m, live);
}

} // namespace ui
