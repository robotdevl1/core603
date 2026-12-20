// The player's settings (see settings.h).
#include "settings.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ui {

// one of Scud Race Plus's lines (after "scud_"); false: not one of them
static bool scud_key(const char* k, int v, m3::ScudSettings& s) {
    using S = m3::ScudSettings;
    auto laps = [&](int c) { s.laps[c] = std::clamp(v, S::LAPS_MIN[c], S::LAPS_MAX); return true; };
    if (!strcmp(k, "country")) s.country = std::clamp(v, 0, 2);
    else if (!strcmp(k, "difficulty")) s.difficulty = std::clamp(v, 0, 3);
    else if (!strcmp(k, "game_mode")) s.game_mode = std::clamp(v, 0, 2);
    else if (!strcmp(k, "laps_super_beginner")) return laps(S::SB);
    else if (!strcmp(k, "laps_beginner_day")) return laps(S::BD);
    else if (!strcmp(k, "laps_beginner_night")) return laps(S::BN);
    else if (!strcmp(k, "laps_medium")) return laps(S::MEDIUM);
    else if (!strcmp(k, "laps_expert")) return laps(S::EXPERT);
    else if (!strcmp(k, "attract_sound")) s.advertise = v != 0;
    else if (!strcmp(k, "coin_setting")) s.coin_setting = std::clamp(v, 1, 27);
    else return false;
    return true;
}

bool Settings::load(const std::string& path) {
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
        for (int a = 0; a < ACTION_COUNT && !bound; a++) {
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
        else if (!strcmp(key, "car_shadow")) car_shadow = v != 0;
        else if (!strcmp(key, "baked_light")) baked_light = v != 0;
        else if (!strcmp(key, "flame_light")) flame_light = v != 0;
        else if (!strcmp(key, "bloom")) bloom = v != 0;
        else if (!strcmp(key, "gpu_driver")) gpu_driver = sv;
        else if (!strcmp(key, "beginner")) beginner = v ? 1 : 0;
        else if (!strcmp(key, "scud_courses")) scud_courses = v != 0;
        else if (!strcmp(key, "scud_start")) scud_rolling = v != 0;
        else if (!strcmp(key, "lighting")) lighting = std::clamp(v, 0, 1);
        else if (!strcmp(key, "texture_filter")) texture_filter = std::clamp(v, 0, 2);
        else if (!strcmp(key, "msaa")) msaa = v >= 8 ? 8 : v >= 4 ? 4 : v >= 2 ? 2 : 1;
        else if (!strcmp(key, "render_height")) render_height = v <= 0 ? 0 : v <= 540 ? 540 : v <= 720 ? 720 : 1080;
        else if (!strcmp(key, "volume")) volume = std::clamp(v, 0, 100);
        else if (!strcmp(key, "music_volume")) music_volume = std::clamp(v, 0, 100);
        else if (!strcmp(key, "sfx_volume")) sfx_volume = std::clamp(v, 0, 100);
        else if (!strcmp(key, "max_aspect")) max_aspect = std::clamp(v, 0, 2);
        else if (!strcmp(key, "menu_colours")) menu_colour = std::clamp(v, 0, 2);
        // before 2026-12-08 (yellow the default): yellow there means none chosen, now red
        else if (!strcmp(key, "menu_colour")) menu_colour = v == 1 ? 1 : 2;
        else if (!strcmp(key, "menu_music")) menu_music = std::clamp(v, 0, 0x12);
        else if (!strcmp(key, "scud_menu_music")) scud_menu_music = std::clamp(v, 0, 9);
        else if (!strcmp(key, "dead_zone")) dead_zone = std::clamp(v, 0, 90);
        else if (!strcmp(key, "wheel_dead_zone")) wheel_dead_zone = std::clamp(v, 0, 50);
        else if (!strcmp(key, "wheel_range")) wheel_range = std::clamp(v, 20, 100);
        else if (!strcmp(key, "force_strength")) force_strength = v <= 0 ? 0 : std::clamp(v, 25, 100);
        else if (!strcmp(key, "pad_rumble")) pad_rumble = v != 0;
        else if (!strcmp(key, "force_reverse")) force_reverse = v != 0;
        else if (!strcmp(key, "steer_speed")) steer_speed = std::clamp(v, 1, 10);
        else if (!strcmp(key, "link_port")) link_port = std::clamp(v, 1024, 65534);
        else if (!strcmp(key, "link_address")) link_address = sv.substr(0, 63);
        else if (!strcmp(key, "game")) { if (!sv.empty()) game_set = sv.substr(0, 31); }
        else if (!strncmp(key, "scud_", 5) && scud_key(key + 5, v, scud)) scud_known = true;
        else if (!strcmp(key, "difficulty")) { game.difficulty = std::clamp(v, 0, 3); game_known = true; }
        else if (!strcmp(key, "game_mode")) { game.game_mode = std::clamp(v, 0, 6); game_known = true; }
        else if (!strcmp(key, "laps_beginner")) { game.laps[0] = std::clamp(v, 8, 16); game_known = true; }
        else if (!strcmp(key, "laps_advanced")) { game.laps[1] = std::clamp(v, 4, 12); game_known = true; }
        else if (!strcmp(key, "laps_expert")) { game.laps[2] = std::clamp(v, 2, 8); game_known = true; }
        else if (!strcmp(key, "vocal")) { game.vocal = v ? 1 : 0; game_known = true; }
        else if (!strcmp(key, "country")) { game.country = std::clamp(v, 0, 4); game_known = true; }
        else if (!strcmp(key, "attract_sound")) { game.advertise = v != 0; game_known = true; }
        else if (!strcmp(key, "coin_setting")) { game.coin_setting = std::clamp(v, 1, 27); game_known = true; }
    }
    fclose(f);
    return true;
}

bool Settings::save(const std::string& path) const {
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return false;
    fprintf(f, "# Cab603 settings\n");
    fprintf(f, "# the game played (its saves in a folder of that name): dayto2pe, scudplus\ngame = %s\n", game_set.c_str());
    fprintf(f, "# BEGINNER's scenery: 0 outdoor, 1 the dome (Battle on the Edge's)\nbeginner = %d\n", beginner);
    fprintf(f, "# with game = dayto2pe: 1 = the main menu's Game \"Daytona USA 2 + Scud\" (Scud Race's courses on our select; needs scudplus)\nscud_courses = %d\n", scud_courses);
    fprintf(f, "# Scud's courses' start: 0 each its own (MEDIUM and EXPERT standing), 1 all rolling\nscud_start = %d\n", scud_rolling);
    fprintf(f, "fullscreen = %d\nwidescreen = %d\nshow_fps = %d\nsmooth = %d\n# 0 the arcade's lighting, 1 enhanced (per pixel, specular highlights)\nlighting = %d\n# 0 the arcade's texture filter, 1 smooth (less shimmer far away), 2 sharp (smooth, close textures upscaled)\ntexture_filter = %d\n# anti-aliasing samples: 1 off, 2, 4, 8\nmsaa = %d\n# the picture drawn this many lines high, scaled up to the screen: 0 the screen's own, 540, 720, 1080\nrender_height = %d\nvolume = %d\n", fullscreen, widescreen, show_fps, smooth, lighting, texture_filter, msaa, render_height, volume);
    fprintf(f, "# the player's car: 1 a shadow under it as the AI cars have, 0 none (the arcade's)\ncar_shadow = %d\n", car_shadow);
    fprintf(f, "# Scud Race's courses: 1 the cars darken in tunnels and under bridges (light baked with the course), 0 the arcade's light everywhere\nbaked_light = %d\n", baked_light);
    fprintf(f, "# Scud Race's courses: 1 the torches light the cars and walls near them, 0 the arcade's light\nflame_light = %d\n", flame_light);
    fprintf(f, "# 1 a glow round the brightest things (lamps, flames, tail lights, the sun's glints), 0 none (the arcade's)\nbloom = %d\n", bloom);
#ifdef __ANDROID__
    fprintf(f, "# a Vulkan driver installed in the app's drivers/ folder (its folder's name; Adreno only), empty the phone's own\ngpu_driver = %s\n", gpu_driver.c_str());
#endif
    fprintf(f, "# widescreen at most: 0 the whole screen, 1 16:9, 2 21:9 (bars beyond)\nmax_aspect = %d\n", max_aspect);
    fprintf(f, "# the menu's colour: 0 yellow, 1 blue, 2 red\nmenu_colours = %d\n", menu_colour);
    fprintf(f, "music_volume = %d\nsfx_volume = %d\n", music_volume, sfx_volume);
    fprintf(f, "# the music board's tune behind the menus (0 none, 1-18 its tunes)\nmenu_music = %d\n", menu_music);
    fprintf(f, "# Scud Race Plus's menu tune (0 none, 1-9 its music board's)\nscud_menu_music = %d\n", scud_menu_music);
    fprintf(f, "# gamepad sticks: percent ignored around the middle\ndead_zone = %d\n", dead_zone);
    fprintf(f, "# wheels and other joysticks: percent ignored around the middle\nwheel_dead_zone = %d\n", wheel_dead_zone);
    fprintf(f, "# wheels: full lock at this percent of the wheel's turn each way (20..100; a 900-degree wheel at 30: 135 degrees)\nwheel_range = %d\n", wheel_range);
    fprintf(f, "# force feedback from the drive board: percent (0 off, 25..100), pads' rumble (0 / 1), a wheel's pushes reversed (0 / 1)\n"
               "force_strength = %d\npad_rumble = %d\nforce_reverse = %d\n", force_strength, pad_rumble ? 1 : 0, force_reverse ? 1 : 0);
    fprintf(f, "# keyboard steering: full lock in 1/N seconds (1..10)\nsteer_speed = %d\n", steer_speed);
    fprintf(f, "# linked play: the TCP port (the host's beacon on the next one, UDP) and the address last joined\nlink_port = %d\nlink_address = %s\n", link_port, link_address.c_str());
    if (game_known) {
        fprintf(f, "# the arcade's own settings (written into its EEPROM when the board starts)\n"
                   "# difficulty 0 easy .. 3 hardest; game_mode 0 normal (sprint), 1 grand prix, 2..6 100..500 miles;\n"
                   "# vocal 1 Mitsuyoshi, 0 Dennis; coin_setting 1..26 (the TEST menu's #), 27 free play;\n"
                   "# country 0 international, 1 Japan, 2 USA, 3 export, 4 Australia\n");
        fprintf(f, "difficulty = %d\ngame_mode = %d\nlaps_beginner = %d\nlaps_advanced = %d\nlaps_expert = %d\n"
                   "vocal = %d\nattract_sound = %d\ncoin_setting = %d\n", game.difficulty, game.game_mode, game.laps[0],
                game.laps[1], game.laps[2], game.vocal, game.advertise, game.coin_setting);
        fprintf(f, "country = %d\n", game.country);
    }
    if (scud_known) {
        const m3::ScudSettings& c = scud;
        fprintf(f, "# Scud Race Plus's own settings (into its EEPROM when the board starts): country 0 Japan,\n"
                   "# 1 USA, 2 export; difficulty 0 easy .. 3 hardest; game_mode 0 normal (sprint), 1 grand prix,\n"
                   "# 2 endurance; laps (outside Japan, normal mode) each from the game's default to 9;\n"
                   "# coin_setting 1..26 (the TEST menu's #), 27 free play\n");
        fprintf(f, "scud_country = %d\nscud_difficulty = %d\nscud_game_mode = %d\nscud_laps_super_beginner = %d\n"
                   "scud_laps_beginner_day = %d\nscud_laps_beginner_night = %d\nscud_laps_medium = %d\nscud_laps_expert = %d\n"
                   "scud_attract_sound = %d\nscud_coin_setting = %d\n", c.country, c.difficulty, c.game_mode,
                c.laps[c.SB], c.laps[c.BD], c.laps[c.BN], c.laps[c.MEDIUM], c.laps[c.EXPERT], c.advertise, c.coin_setting);
    }
    fprintf(f, "# controls: key_ = an SDL key name; pad_ = a gamepad input (a b x y back start\n"
               "# leftshoulder rightshoulder dpup.. lefttrigger righttrigger leftx- leftx+ lefty- ..)\n"
               "# or, for a wheel or other joystick, jbuttonN, jhatNup/down/left/right, jaxisN- or\n"
               "# jaxisN+ (half an axis, from the middle) or jaxisN~+ / jaxisN~- (a whole axis:\n"
               "# pedals; ~- when the pedal rests at the top). ./cab603 --controllers lists them.\n"
               "# none = not bound\n");
    for (int a = 0; a < ACTION_COUNT; a++)
        fprintf(f, "key_%s = %s\npad_%s = %s\n", action_key(a), bind[a].key.empty() ? "none" : bind[a].key.c_str(),
                action_key(a), bind[a].pad.empty() ? "none" : bind[a].pad.c_str());
    fclose(f);
    return true;
}

} // namespace ui
