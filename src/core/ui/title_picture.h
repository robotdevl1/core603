// The title picture for the menus' arcade look (local/plans/INGAME_MENU_PLAN.md
// step 3; TECHNICAL 10c): one frame of the attract's 3D (Daytona 2: frame
// 1990, the two cars side by side), kept on the player's machine as its
// built scene and texture sheets (data/<set>/title.scene, deflated), and
// drawn by the window's renderer at the window's own size and shape: wide,
// 1.2x the window, cut at the top, the cars' middle across (the maintainer's
// crop, 2026-12-14). Nothing of the game is in the program. Our code.
#pragma once
#include "arcade_look.h"
#include <cstdint>
#include <string>
#include <vector>

namespace m3 { class VkRenderer; struct Scene; }

namespace ui {

// the attract's frame after power on (no inputs, SINGLE EEPROM); 0: none known
// (the game's ArcadeLook, arcade_look.h; Cab603's: games/cab_prepare.cpp)
inline uint64_t title_frame(const std::string& set) { return arcade_look(set).title_frame; }
inline std::string title_scene_path(const std::string& set_dir) { return set_dir + "/title.scene"; }
// raised when the way it is made changes: an older file is made again
constexpr uint32_t TITLE_SCENE_VERSION = 1;
// the crop: drawn at this many times the window, its top kept, centred
// across at title_centre_x of the drawn width (Daytona 2: the two cars' middle)
constexpr float TITLE_ZOOM = 1.2f;
inline float title_centre_x(const std::string& set) { return arcade_look(set).title_centre_x; }
// drawn plain: no bloom, the arcade's lighting (no specular)
inline bool title_plain(const std::string& set) { return arcade_look(set).title_plain; }

// the scene (its HUD viewports, the AM Annex emblem, left out) and sheets to the file
bool save_title_scene(const std::string& path, const m3::Scene& scene, const std::vector<uint16_t>& sheet0,
                      const std::vector<uint16_t>& sheet1, std::string& err);
bool load_title_scene(const std::string& path, m3::Scene& scene, std::vector<uint16_t>& sheet0, std::vector<uint16_t>& sheet1);
// there and made the current way (its header read)
bool title_scene_current(const std::string& path);
// drawn at w x h for the set (its crop and look, above; the renderer's output
// settings put back after; light: the moving water's pattern, the picture then split,
// ArcadeLook::title_split; empty: a whole picture;
// layers: the pictures in rgba, one under the other, front to back (ArcadeLook::title_layer; else 1); the caller's next game frame must send its sheets again)
bool draw_title_picture(m3::VkRenderer& gpu, const m3::Scene& scene, const std::vector<uint16_t>& sheet0,
                        const std::vector<uint16_t>& sheet1, int w, int h, const std::string& set, std::vector<uint32_t>& rgba, TitleLight& light, int& layers);

} // namespace ui
