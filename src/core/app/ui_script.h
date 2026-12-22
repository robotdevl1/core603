#pragma once
// Tests in the window: keys pushed at given seconds (M3_UI_SCRIPT="1.5:Return,4:Down,6-9:F7,7:=abc":
// F7 held 6-9 s, "abc" typed; "PadStart": a game pad's Start button, as its
// events alone; "Mouse+40-25": the mouse moved right 40, up 25; "MouseLeft",
// "MouseRight": its buttons, tapped or held as keys), as SDL events inside this program; pictures of the window
// at given seconds (M3_UI_SHOTS="2,5.5", to --shot-dir or SAVE/shots), menus included.
// The app shell's (core); moved from main.cpp (core split step 6a). Our code (MIT).
#include "core/tools/image.h"
#include "core/platform/fs.h"
#include "core/video/vk_renderer.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace app {

class UiScript {
public:
    // read once from the environment
    UiScript() {
        if (const char* sc = getenv("M3_UI_SCRIPT")) {
            std::string v = sc;
            for (size_t p = 0; p < v.size();) {
                size_t c = v.find(',', p); if (c == std::string::npos) c = v.size();
                std::string item = v.substr(p, c - p);
                size_t colon = item.find(':');
                if (colon != std::string::npos) {
                    // "T:KEY" a tap; "T-U:KEY" held from T to U seconds
                    const std::string when = item.substr(0, colon);
                    const size_t dash = when.find('-');
                    double t = atof(when.c_str());
                    double u = dash != std::string::npos ? atof(when.c_str() + dash + 1) : t + 0.08;
                    if (item[colon + 1] == '=') { keys.push_back({t, SDLK_UNKNOWN, false, item.substr(colon + 2)}); p = c + 1; continue; }   // "T:=TEXT" typed
                    if (item.substr(colon + 1) == "PadStart") { keys.push_back({t, SDLK_UNKNOWN, false, "", true}); keys.push_back({u, SDLK_UNKNOWN, true, "", true}); p = c + 1; continue; }
                    if (item.compare(colon + 1, 5, "Mouse") == 0) {
                        const std::string what = item.substr(colon + 6);
                        Mouse m;
                        if (what == "Left" || what == "Right") {
                            m.button = what == "Left" ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
                            m.t = t; m.down = true; mouse.push_back(m);
                            m.t = u; m.down = false; mouse.push_back(m);
                        } else if (sscanf(what.c_str(), "%f%f", &m.dx, &m.dy) == 2) { m.t = t; mouse.push_back(m); }
                        else fprintf(stderr, "M3_UI_SCRIPT: no mouse move %s\n", item.c_str());
                        p = c + 1;
                        continue;
                    }
                    SDL_Keycode k = SDL_GetKeyFromName(item.substr(colon + 1).c_str());
                    if (k != SDLK_UNKNOWN) { keys.push_back({t, k, false}); keys.push_back({u, k, true}); }
                    else fprintf(stderr, "M3_UI_SCRIPT: no key %s\n", item.c_str() + colon + 1);
                }
                p = c + 1;
            }
        }
        if (const char* sh = getenv("M3_UI_SHOTS")) for (char* p = const_cast<char*>(sh); *p;) { shots.push_back(strtod(p, &p)); if (*p == ',') p++; else break; }
    }
    // the keys due by now pushed as events; held keys in held() (the game's keys read the keyboard's state)
    // returns true when a key's held state changed (Controls::script_keys = held())
    bool push_due(double now) {
        bool keys_changed = false;
        for (Mouse& m : mouse)
            if (m.t >= 0 && now >= m.t) {
                SDL_Event ev{};
                if (m.button) {
                    ev.type = m.down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                    ev.button.button = m.button;
                    ev.button.down = m.down;
                } else {
                    ev.type = SDL_EVENT_MOUSE_MOTION;
                    ev.motion.xrel = m.dx; ev.motion.yrel = m.dy;
                }
                SDL_PushEvent(&ev);
                m.t = -1;
            }
        for (auto& k : keys)
            if (k.t >= 0 && now >= k.t && !k.text.empty()) {
                SDL_Event ev{};
                ev.type = SDL_EVENT_TEXT_INPUT;
                ev.text.text = k.text.c_str();   // lives as long as the script
                SDL_PushEvent(&ev);
                k.t = -1;
            } else if (k.t >= 0 && now >= k.t && k.pad) {
                SDL_Event ev{};
                ev.type = k.up ? SDL_EVENT_GAMEPAD_BUTTON_UP : SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                ev.gbutton.button = SDL_GAMEPAD_BUTTON_START;
                ev.gbutton.down = !k.up;
                SDL_PushEvent(&ev);
                k.t = -1;
            } else if (k.t >= 0 && now >= k.t) {
                SDL_Event ev{};
                ev.type = k.up ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN;
                ev.key.key = k.key;
                ev.key.scancode = SDL_GetScancodeFromKey(k.key, nullptr);
                ev.key.down = !k.up;
                SDL_PushEvent(&ev);
                held_[ev.key.scancode] = !k.up;
                keys_changed = true;
                k.t = -1;
            }
        return keys_changed;
    }
    const bool* held() const { return held_; }
    // the pictures due by now: dir/ui_NNN.N.png
    void shoot(double now, m3::VkRenderer& gpu, const std::string& dir) {
        for (size_t i = 0; i < shots.size(); i++)
            if (shots[i] >= 0 && now >= shots[i]) {
                shots[i] = -1;
                plat::make_dir(dir);
                std::vector<uint32_t> px;
                gpu.read_back(px);
                char name[64];
                snprintf(name, sizeof name, "/ui_%05.1f.png", now);
                std::string path = dir + name;
                if (write_png(path.c_str(), px.data(), gpu.output().width, gpu.output().height)) printf("picture: %s\n", path.c_str());
            }
    }

private:
    struct Key { double t; SDL_Keycode key; bool up; std::string text; bool pad = false; };
    struct Mouse { double t = 0; float dx = 0, dy = 0; Uint8 button = 0; bool down = false; };
    std::vector<Key> keys;
    std::vector<Mouse> mouse;
    std::vector<double> shots;
    bool held_[SDL_SCANCODE_COUNT] = {};
};

} // namespace app
