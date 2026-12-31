// The player's settings (see settings.h).
#include "settings.h"
#include "../platform/app_name.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ui {

bool Settings::load(const std::string& path, GameLines* game) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return false;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char key[64], val[128] = {};
        if (line[0] == '#' || sscanf(line, " %63[^= ] = %127[^\r\n]", key, val) < 1) continue;
        std::string sv = val;   // the rest of the line, trimmed ("Right Shift")
        while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) sv.pop_back();
        int v = int(strtol(val, nullptr, 0));
        bool bound = false;
        for (int a = 0; a < action_count() && !bound; a++) {
            std::string id = action_key(a);
            std::string got = sv == "none" ? "" : sv;
            if (key == "key_" + id) { bind[a].key = key_reserved(got) ? bind[a].key : got; bound = true; }
            else if (key == "pad_" + id) { bind[a].pad = got; bound = true; }
        }
        if (bound) continue;
        if (!strcmp(key, "fullscreen")) fullscreen = v != 0;
        else if (!strcmp(key, "widescreen")) widescreen = v != 0;
        else if (!strcmp(key, "show_fps")) show_fps = v != 0;
        else if (!strcmp(key, "smooth")) smooth = v != 0;
        else if (!strcmp(key, "bloom")) bloom = v != 0;
        else if (!strcmp(key, "gpu_driver")) gpu_driver = sv;
        else if (!strcmp(key, "lighting")) lighting = std::clamp(v, 0, 1);
        else if (!strcmp(key, "texture_filter")) texture_filter = std::clamp(v, 0, 2);
        else if (!strcmp(key, "msaa")) msaa = v >= 8 ? 8 : v >= 4 ? 4 : v >= 2 ? 2 : 1;
        else if (!strcmp(key, "render_height")) render_height = v <= 0 ? 0 : v <= 240 ? 240 : v <= 384 ? 384 : v <= 540 ? 540 : v <= 720 ? 720 : 1080;
        else if (!strcmp(key, "scale_3d")) scale_3d = nearest_scale_3d(v);
        else if (!strcmp(key, "ambient_occlusion")) ao = std::clamp(v, 0, 3);
        else if (!strcmp(key, "motion_blur")) motion_blur = std::clamp(v, 0, 2);
        else if (!strcmp(key, "hdr")) hdr = v != 0;
        else if (!strcmp(key, "hdr_white")) hdr_white = nearest_hdr_white(v);
        else if (!strcmp(key, "crt")) crt = std::clamp(v, 0, 4);
        else if (!strcmp(key, "crt_lines")) { crt_lines = 0; for (int n : CRT_LINES) if (n == v) crt_lines = v; }
        else if (!strcmp(key, "crt_gaps")) crt_gaps = std::clamp(v, 0, 2);
        else if (!strcmp(key, "crt_curve")) crt_curve = std::clamp(v, 0, 2);
        else if (!strcmp(key, "volume")) volume = std::clamp(v, 0, VOLUME_MAX);
        else if (!strcmp(key, "music_volume")) music_volume = std::clamp(v, 0, 100);
        else if (!strcmp(key, "sfx_volume")) sfx_volume = std::clamp(v, 0, 100);
        else if (!strcmp(key, "engine_volume")) engine_volume = std::clamp(v, 0, 100);
        else if (!strcmp(key, "voice_volume")) voice_volume = std::clamp(v, 0, 100);
        else if (!strcmp(key, "max_aspect")) max_aspect = std::clamp(v, 0, 2);
        else if (!strcmp(key, "menu_colours")) menu_colour = std::clamp(v, 0, 2);
        // before 2026-12-08 (yellow the default): yellow there means none chosen, now red
        else if (!strcmp(key, "menu_colour")) menu_colour = v == 1 ? 1 : 2;
        else if (!strcmp(key, "dead_zone")) dead_zone = std::clamp(v, 0, 90);
        else if (!strcmp(key, "wheel_dead_zone")) wheel_dead_zone = std::clamp(v, 0, 50);
        else if (!strcmp(key, "wheel_range")) wheel_range = std::clamp(v, 20, 100);
        else if (!strcmp(key, "force_strength")) force_strength = v <= 0 ? 0 : std::clamp(v, 25, 100);
        else if (!strcmp(key, "pad_rumble")) pad_rumble = v != 0;
        else if (!strcmp(key, "force_reverse")) force_reverse = v != 0;
        else if (!strcmp(key, "steer_speed")) steer_speed = std::clamp(v, 1, 10);
        else if (!strcmp(key, "game")) { if (!sv.empty()) game_set = sv.substr(0, 31); }
        else if (game) game->load_line(key, sv, v);
    }
    fclose(f);
    return true;
}

// the first start with an engine slider: effects at 80 were the old default, now
// 100; the engine half the effects (TECHNICAL 6 "The engine's own volume"). Not half: as the effects, which stay
void Settings::first_engine_volume(bool half) {
    if (engine_volume >= 0) return;
    if (!half) { engine_volume = sfx_volume; return; }
    if (sfx_volume == 80) sfx_volume = 100;
    engine_volume = sfx_volume / 2;
}

void Settings::reset(bool engine, bool engine_half, bool voices) {
    Settings d;
    if (game_bloom) d.bloom_by_default();
    if (engine) d.first_engine_volume(engine_half);
    if (voices) d.first_voice_volume();
    // not on the page: kept
    d.dead_zone = dead_zone; d.wheel_dead_zone = wheel_dead_zone; d.wheel_range = wheel_range;
    d.force_strength = force_strength; d.pad_rumble = pad_rumble; d.force_reverse = force_reverse;
    d.steer_speed = steer_speed; d.gpu_driver = gpu_driver; d.bind = bind; d.game_set = game_set;
    *this = d;
}

const Settings::Quality Settings::QUALITIES[QUALITY_COUNT] = {
    // name, lighting, textures, MSAA, lines, bloom, AO
    {"Lowest", 0, 0, 1, 540, false, 0},
    {"Low", 1, 0, 1, 720, false, 0},
    {"Medium", 1, 1, 4, 0, false, 0},
    {"High", 1, 1, 4, 0, false, 2},
    {"Highest", 1, 2, 8, 0, false, 3},
};

void Settings::bloom_by_default() {
    int at = 2;   // the level the defaults stand at (a phone's: Low)
    for (int l = 0; l < QUALITY_COUNT; l++) if (quality_is(l)) at = l;
    game_bloom = true;
    bloom = quality_bloom(at);
}

void Settings::set_quality(int level) {
    const Quality& q = QUALITIES[std::clamp(level, 0, QUALITY_COUNT - 1)];
    lighting = q.lighting; texture_filter = q.texture_filter; msaa = q.msaa; render_height = q.render_height;
    bloom = quality_bloom(std::clamp(level, 0, QUALITY_COUNT - 1)); ao = q.ao;
}

bool Settings::quality_is(int level) const {
    if (level < 0 || level >= QUALITY_COUNT) return false;
    const Quality& q = QUALITIES[level];
    return lighting == q.lighting && texture_filter == q.texture_filter && msaa == q.msaa && render_height == q.render_height
        && bloom == quality_bloom(level) && ao == q.ao;
}

int Settings::nearest_scale_3d(int percent) {
    if (percent <= 0) return 100;
    int best = 100;
    for (int s : SCALES_3D) if (std::abs(s - percent) < std::abs(best - percent)) best = s;
    return best;
}

int Settings::nearest_hdr_white(int nits) {
    int best = HDR_WHITES[0];
    for (int n : HDR_WHITES) if (std::abs(n - nits) < std::abs(best - nits)) best = n;
    return best;
}

bool Settings::save(const std::string& path, const GameLines* game) const {
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return false;
    fprintf(f, "# %s settings\n", plat::app_name().c_str());
    fprintf(f, "# the game played: its set (its saves in a folder of that name)\ngame = %s\n", game_set.c_str());
    fprintf(f, "fullscreen = %d\nwidescreen = %d\nshow_fps = %d\nsmooth = %d\n# 0 the arcade's lighting, 1 enhanced (per pixel, specular highlights)\nlighting = %d\n# 0 the arcade's texture filter, 1 smooth (less shimmer far away), 2 sharp (smooth, close textures upscaled)\ntexture_filter = %d\n# anti-aliasing samples: 1 off, 2, 4, 8\nmsaa = %d\n# the picture drawn this many lines high, scaled up to the screen: 0 the screen's own, 1080, 720, 540, 384 (the arcade's), 240 (a television's)\nrender_height = %d\nvolume = %d\n", fullscreen, widescreen, show_fps, smooth, lighting, texture_filter, msaa, render_height, volume);
    fprintf(f, "# the 3D's own resolution, percent of the picture's (50, 67, 75, 85, 100, 125, 150, 200); the HUD and the menus always at 100\nscale_3d = %d\n", scale_3d);
    fprintf(f, "# 1 a glow round the brightest things (lamps, flames, tail lights, the sun's glints), 0 none (the arcade's)\nbloom = %d\n", bloom);
    fprintf(f, "# soft shade where little light gets in (under the cars, along the walls): 0 off (the arcade's), 1 low, 2 medium, 3 high\nambient_occlusion = %d\n", ao);
    fprintf(f, "# the road and the scenery blurred by speed: 0 off (the arcade's), 1 low, 2 high\nmotion_blur = %d\n", motion_blur);
    fprintf(f, "# 1 HDR where the screen offers it (lamps and glints brighter than white), 0 none; the brightness of white then, in nits (100, 150, 200, 250, 300, 400, 500, 600 or 800)\nhdr = %d\nhdr_white = %d\n", hdr, hdr_white);
    fprintf(f, "# the look of an arcade tube: 0 off, 1 scanlines, 2 scanlines and colour stripes, 3 like a Trinitron, 4 like a JVC\ncrt = %d\n", crt);
    fprintf(f, "# its lines down the screen (0 by itself, 240, 288, 384, 480), the gaps between them (0 thin, 1 normal, 2 thick), its glass (0 flat, 1 slightly curved, 2 curved)\ncrt_lines = %d\ncrt_gaps = %d\ncrt_curve = %d\n", crt_lines, crt_gaps, crt_curve);
#ifdef __ANDROID__
    fprintf(f, "# a Vulkan driver installed in the app's drivers/ folder (its folder's name; Adreno only), empty the phone's own\ngpu_driver = %s\n", gpu_driver.c_str());
#endif
    fprintf(f, "# widescreen at most: 0 the whole screen, 1 16:9, 2 21:9 (bars beyond)\nmax_aspect = %d\n", max_aspect);
    fprintf(f, "# the menu's colour: 0 yellow, 1 blue, 2 red\nmenu_colours = %d\n", menu_colour);
    fprintf(f, "music_volume = %d\nsfx_volume = %d\n", music_volume, sfx_volume);
    if (engine_volume >= 0) fprintf(f, "# the player's own engine, or what the game's slider under Effects names (the other effects: sfx_volume)\nengine_volume = %d\n", engine_volume);
    if (voice_volume >= 0) fprintf(f, "# the voices the game's Voices slider names (the other effects: sfx_volume)\nvoice_volume = %d\n", voice_volume);
    fprintf(f, "# gamepad sticks: percent ignored around the middle\ndead_zone = %d\n", dead_zone);
    fprintf(f, "# wheels and other joysticks: percent ignored around the middle\nwheel_dead_zone = %d\n", wheel_dead_zone);
    fprintf(f, "# wheels: full lock at this percent of the wheel's turn each way (20..100; a 900-degree wheel at 30: 135 degrees)\nwheel_range = %d\n", wheel_range);
    fprintf(f, "# force feedback from the drive board: percent (0 off, 25..100), pads' rumble (0 / 1), a wheel's pushes reversed (0 / 1)\n"
               "force_strength = %d\npad_rumble = %d\nforce_reverse = %d\n", force_strength, pad_rumble ? 1 : 0, force_reverse ? 1 : 0);
    fprintf(f, "# keyboard steering: full lock in 1/N seconds (1..10)\nsteer_speed = %d\n", steer_speed);
    if (game) game->save_lines(f);
    fprintf(f, "# controls: key_ = an SDL key name; pad_ = a gamepad input (a b x y back start\n"
               "# leftshoulder rightshoulder dpup.. lefttrigger righttrigger leftx- leftx+ lefty- ..)\n"
               "# or, for a wheel or other joystick, jbuttonN, jhatNup/down/left/right, jaxisN- or\n"
               "# jaxisN+ (half an axis, from the middle) or jaxisN~+ / jaxisN~- (a whole axis:\n"
               "# pedals; ~- when the pedal rests at the top). ./cab603 --controllers lists them.\n"
               "# none = not bound\n");
    for (int a = 0; a < action_count(); a++)
        fprintf(f, "key_%s = %s\npad_%s = %s\n", action_key(a), bind[a].key.empty() ? "none" : bind[a].key.c_str(),
                action_key(a), bind[a].pad.empty() ? "none" : bind[a].pad.c_str());
    fclose(f);
    return true;
}

} // namespace ui
