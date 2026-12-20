// The player's settings, kept in save/settings.ini (key = value lines;
// written back with every setting, so the file lists what can be set).
// The menu (stage 7) will change them; until then, edit the file.
#pragma once
#include "bindings.h"
#include "../../games/daytona/d2_eeprom.h"
#include <string>

namespace ui {

struct Settings {
#ifdef __ANDROID__
    // a phone's GPU (the Pixel 3's Adreno 630, TECHNICAL 17 "Phase 2: the Pixel 3's frame
    // time"): drawn at 720 lines, no multisampling, no bloom, the arcade's texture filter
    Settings() { texture_filter = 0; msaa = 1; render_height = 720; bloom = false; }
#endif
    bool fullscreen = true;
    bool widescreen = true;
    bool show_fps = false;
    int lighting = 1;          // 0 the arcade's (per vertex), 1 enhanced (per pixel, specular highlights)
    int texture_filter = 1;    // 0 the arcade's bilinear, 1 smooth (less shimmer far away), 2 sharp (smooth + close textures upscaled, bicubic)
    int msaa = 4;              // anti-aliasing samples: 1 off, 2, 4, 8
    int render_height = 0;     // the picture drawn this many lines high and scaled up to the window (0: the window's own; 540, 720, 1080)
    bool smooth = true;        // motion smoothing: pictures drawn between the board's 57.5 a second
    bool baked_light = true;   // light along the track on Scud's courses (RaceState::baked_light)
    bool bloom = true;         // a glow round lamps, flames and glints (RenderSettings::bloom, TECHNICAL 5d "Bloom")
    bool flame_light = true;   // Scud's torches light what is near them (RaceState::flame_light)
    bool car_shadow = false;    // the player's car gets the shadow the game gives the AI cars (RaceState::car_shadow)
    int beginner = 0;          // BEGINNER's scenery: 0 outdoor (PE's), 1 the dome (Battle on the Edge's; needs daytona2.zip)
    bool scud_courses = false; // the course select: Daytona 2's own, or Scud Race's (ours, grafted in BEGINNER's slot; needs scudplus)
    bool scud_rolling = false; // Scud's courses: false each its own start (MEDIUM, EXPERT standing, as in Scud), true all rolling
    int volume = 80;           // 0..100: everything
    int music_volume = 100;    // 0..100: the music board (the DSB2) and the menu's music
    int sfx_volume = 80;       // 0..100: the sound board (engines, voices, effects); 80 by default (the maintainer, 2026-12-16)
    int max_aspect = 0;        // widescreen at most: 0 the whole screen, 1 16:9, 2 21:9
    static float aspect_of(int m) { return m == 1 ? 16.0f / 9.0f : m == 2 ? 21.0f / 9.0f : 0.0f; }
    int menu_colour = 2;       // 0 yellow, 1 blue, 2 red (the default)
    int menu_music = 18;       // the music board's tune behind the menus (MENU_TUNES), 0 none; 18 by default (the maintainer's choice, 2026-12-04)
    int scud_menu_music = 1;   // Scud Race Plus's (its DSBZ80's music 1-9), 0 none
    int dead_zone = 15;        // gamepad sticks: percent ignored around the middle
    int wheel_dead_zone = 0;   // wheels (joystick axes SDL does not map as a gamepad): percent ignored around the middle
    int wheel_range = 100;     // wheels: full lock at this percent of the wheel's turn each way (20..100)
    int force_strength = 70;   // force feedback, percent (0 off, 25..100; 70 the maintainer's choice, 2026-12-10)
    bool pad_rumble = true;    // gamepads rumble from the drive board's shaker and jolts
    bool force_reverse = false; // a wheel pushed the wrong way: the other
    int steer_speed = 3;       // keyboard steering: full lock in 1/N s (eased, 1..10)
    int link_port = 9178;      // linked play: TCP (the beacon on link_port + 1, UDP)
    std::string link_address; // the host last joined by its address
    std::string gpu_driver;    // Android, Adreno: a driver installed in <app>/drivers/ (its folder's name), empty the phone's own (TECHNICAL 17 "Custom GPU drivers")
    Bindings bind;             // key_<action> and pad_<action> lines
    // the arcade's operator settings (its TEST menu's GAME and COIN
    // ASSIGNMENTS), written into the board's EEPROM before it powers on;
    // game_known false: none in the file yet (taken from the EEPROM)
    m3::D2Settings game;
    bool game_known = false;
    // Scud Race Plus's (d2_eeprom.h); scud_known false: none in the file yet (from its EEPROM)
    m3::ScudSettings scud;
    bool scud_known = false;
    std::string game_set = "dayto2pe";   // the game played: dayto2pe or scudplus (the main menu's Game)

    bool load(const std::string& path);
    bool save(const std::string& path) const;
};

} // namespace ui
