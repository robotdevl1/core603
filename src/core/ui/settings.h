// The player's settings, kept in save/settings.ini (key = value lines;
// written back with every setting, so the file lists what can be set).
// The menu (stage 7) will change them; until then, edit the file.
#pragma once
#include "bindings.h"
#include <cstdio>
#include <string>

namespace ui {

// A game's own lines in settings.ini (core split step 5a: Cab603's are
// cab::Options, src/games/cab_settings.*): given each line the core does not
// know, written after the core's and before the controls.
struct GameLines {
    virtual ~GameLines() = default;
    virtual bool load_line(const char* key, const std::string& text, int v) = 0;   // false: not one of its
    virtual void save_lines(FILE* f) const = 0;
};

struct Settings {
#ifdef __ANDROID__
    // a phone's GPU (the Pixel 3's Adreno 630, TECHNICAL 17 "Phase 2: the Pixel 3's frame
    // time"): drawn at 720 lines, no multisampling, the arcade's texture filter: QUALITIES' Low
    Settings() { set_quality(1); }
#endif
    bool fullscreen = true;
    bool widescreen = true;
    bool show_fps = false;
    int lighting = 1;          // 0 the arcade's (per vertex), 1 enhanced (per pixel, specular highlights)
    int texture_filter = 1;    // 0 the arcade's bilinear, 1 smooth (less shimmer far away), 2 sharp (smooth + close textures upscaled, bicubic)
    int msaa = 4;              // anti-aliasing samples: 1 off, 2, 4, 8
    int render_height = 0;     // the picture drawn this many lines high and scaled up to the window (RENDER_HEIGHTS; 0: the window's own; 384 the arcade's, 240 a television's)
    static constexpr int RENDER_HEIGHTS[] = {0, 1080, 720, 540, 384, 240};
    int scale_3d = 100;        // the 3D's resolution, percent of the picture's each way (SCALES_3D); the HUD and the menus always whole (RenderSettings::scale_3d, TECHNICAL 5i)
    static constexpr int SCALES_3D[] = {50, 67, 75, 85, 100, 125, 150, 200};
    static int nearest_scale_3d(int percent);
    bool smooth = true;        // motion smoothing: pictures drawn between the board's 57.5 a second
    bool bloom = false;        // a glow round lamps, flames and glints (RenderSettings::bloom, TECHNICAL 5d "Bloom"); off by default (the maintainer, 2026-12-22)
    int motion_blur = 0;       // the world smeared along its motion: 0 off, 1 low, 2 high (RenderSettings::motion_blur, TECHNICAL 5t); in no Quality level
    int ao = 0;                // ambient occlusion: 0 off, 1 low, 2 medium, 3 high (RenderSettings::ao, TECHNICAL 5j)
    bool hdr = false;          // HDR10 output, where the screen offers it (RenderSettings::hdr, TECHNICAL 5m)
    int hdr_white = 200;       // its white, nits (HDR_WHITES)
    int crt = 0;               // the CRT look: 0 off, 1 scanlines, 2 the colour stripes too, 3 a Trinitron's, 4 a JVC's (RenderSettings::crt, TECHNICAL 5p); in no Quality level
    int crt_lines = 0;         // its lines (CRT_LINES), 0 by itself
    int crt_gaps = 1;          // between them: 0 thin, 1 normal, 2 thick
    int crt_curve = 0;         // the glass: 0 flat, 1 slight, 2 full
    static constexpr int CRT_LINES[] = {0, 240, 288, 384, 480};
    static constexpr int HDR_WHITES[] = {100, 150, 200, 250, 300, 400, 500, 600, 800};
    static int nearest_hdr_white(int nits);
    // Settings' Quality: each sets the rows below it that cost the graphics card (the game's
    // own with them: GameRows::set_quality). Not saved: read back from the settings themselves,
    // so a file from before keeps its own. 3D resolution is the player's alone, in no level (TECHNICAL 5o)
    struct Quality { const char* name; int lighting, texture_filter, msaa, render_height; bool bloom; int ao; };
    static constexpr int QUALITY_COUNT = 5;
    static const Quality QUALITIES[QUALITY_COUNT];   // Lowest .. Highest; Medium the PC's defaults, Low the phone's
    // a game whose look asks for bloom (GameModule::bloom_by_default, before load): on by
    // default, and part of Quality's Medium and up; else as QUALITIES has it (off)
    bool game_bloom = false;
    void bloom_by_default();
    bool quality_bloom(int level) const { return QUALITIES[level].bloom || (game_bloom && level >= 2); }
    void set_quality(int level);
    bool quality_is(int level) const;
    static constexpr int VOLUME_MAX = 200;
    int volume = 80;           // 0..VOLUME_MAX: everything; above 100 louder than the game, peaks held (sound/limiter.h)
    int music_volume = 100;    // 0..100: the music board (the DSB2) and the menu's music
    int sfx_volume = 80;       // 0..100: the sound board (engines, voices, effects); 80 by default (the maintainer, 2026-12-16)
    int engine_volume = -1;    // 0..100: the player's engine, where the game marks it (BoardHooks::engine_samples); -1: not chosen yet (first_engine_volume)
    void first_engine_volume(bool half = true);
    int voice_volume = -1;     // 0..100: the voices, where the game marks them (BoardHooks::voice_samples; 50, the middle: its gain, 100 twice that); -1: not chosen yet
    void first_voice_volume() { if (voice_volume < 0) voice_volume = sfx_volume / 2; }   // the middle where the effects are at 100; after first_engine_volume
    // the Settings page's rows as a new player has them; the Controls page's, the graphics
    // driver and the game played stay. engine, voices: the game has that slider (the first-start levels)
    void reset(bool engine, bool engine_half, bool voices);
    int max_aspect = 0;        // widescreen at most: 0 the whole screen, 1 16:9, 2 21:9
    static float aspect_of(int m) { return m == 1 ? 16.0f / 9.0f : m == 2 ? 21.0f / 9.0f : 0.0f; }
    int menu_colour = 2;       // 0 yellow, 1 blue, 2 red (the default)
    int dead_zone = 15;        // gamepad sticks: percent ignored around the middle
    int wheel_dead_zone = 0;   // wheels (joystick axes SDL does not map as a gamepad): percent ignored around the middle
    int wheel_range = 100;     // wheels: full lock at this percent of the wheel's turn each way (20..100)
    int force_strength = 70;   // force feedback, percent (0 off, 25..100; 70 the maintainer's choice, 2026-12-10)
    bool pad_rumble = true;    // gamepads rumble from the drive board's shaker and jolts
    bool force_reverse = false; // a wheel pushed the wrong way: the other
    int steer_speed = 3;       // keyboard steering: full lock in 1/N s (eased, 1..10)
    std::string gpu_driver;    // Android, Adreno: a driver installed in <app>/drivers/ (its folder's name), empty the phone's own (TECHNICAL 17 "Custom GPU drivers")
    Bindings bind;             // key_<action> and pad_<action> lines
    std::string game_set;   // the game played, a set (the main menu's Game); empty: the shell takes the game's first

    bool load(const std::string& path, GameLines* game = nullptr);
    bool save(const std::string& path, const GameLines* game = nullptr) const;
};

} // namespace ui
