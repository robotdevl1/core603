// The game's logo for the front end, made on the player's machine from the
// attract's title screen. Daytona 2: the 3D logo drawn alone (zoomed out, so
// the "2" that runs off the arcade's screen is whole) over black and over
// white, which gives its colours and its alpha. Scud Race: the title is tile
// layers, the letters cut out of the tyre and band they share a layer with
// (make_tile_logo). Then cut to its box with a thin white outline. Kept as
// data/<set>/logo.png. Our code. TECHNICAL.md 10, 14.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <memory>

namespace m3 { class VkRenderer; class Model3; struct Scene; }

namespace ui {

// the attract shows the whole logo at this frame after power on (no inputs)
constexpr uint64_t LOGO_FRAME = 4400;
// Scud Race's attract shows its title (tile layers only) at this frame
constexpr uint64_t SCUD_LOGO_FRAME = 4300;
// the frame a set's title screen shows its logo after power on; 0: not known
inline uint64_t logo_frame(const std::string& set) {
    if (set == "dayto2pe" || set == "daytona2") return LOGO_FRAME;
    if (set == "scudplus") return SCUD_LOGO_FRAME;
    return 0;
}
// how a set's logo is made: raised when that changes, so a logo.png made
// the old way is made again (data/<set>/logo.version holds the number; a
// logo.png alone is version 1). Scud 2: the letters by their white outline
inline int logo_version(const std::string& set) { return set == "scudplus" ? 2 : 1; }
// data/<set>/logo.png there and made the current way
bool logo_current(const std::string& set_dir, const std::string& set);
// after writing data/<set>/logo.png: its logo.version
void mark_logo(const std::string& set_dir, const std::string& set);
// the logo is the title's 3D (Daytona 2), else its tile layers
inline bool logo_is_3d(const std::string& set) { return set == "dayto2pe" || set == "daytona2"; }
// the capture: this size, the arcade picture at this zoom (RenderSettings)
constexpr int LOGO_CAPTURE_W = 1920, LOGO_CAPTURE_H = 1440;
constexpr float LOGO_CAPTURE_ZOOM = 0.6f;

// the same frame over black and over white (0xAABBGGRR, w x h) -> the logo
// cut out, with its outline; false when it does not look like the logo
bool make_logo(const std::vector<uint32_t>& on_black, const std::vector<uint32_t>& on_white, int w, int h,
               std::vector<uint32_t>& rgba, int& lw, int& lh);
// the capture with the renderer: draw(gpu) draws the title frame's scene
// (after the layers are set); the renderer's output settings and layers are
// put back as they were (the caller sets its layers again before its next draw)
bool capture_logo(m3::VkRenderer& gpu, const std::function<void(m3::VkRenderer&)>& draw,
                  std::vector<uint32_t>& rgba, int& lw, int& lh);
// Scud Race's title from the board's tile layers (at SCUD_LOGO_FRAME): the
// "SCUD RACE" letters out of layer 2 (which also holds the tyre and the
// orange band behind them) and "plus" from layer 1, scaled up, outlined;
// false when the layers do not look like that title
bool make_tile_logo(const m3::Model3& b, std::vector<uint32_t>& rgba, int& lw, int& lh);
// the title frame from a board of its own (a background thread; the window
// makes a missing logo so, whether or not the player waits at the menu):
// the set run from power on (a new EEPROM made SINGLE) to logo_frame. Scud:
// `rgba` made from the tile layers; Daytona 2: the title's `scene` and its
// texture sheets, for capture_logo on the window's renderer
struct LogoSource {
    std::vector<uint32_t> rgba;
    int w = 0, h = 0;
    std::shared_ptr<m3::Scene> scene;
    std::vector<uint16_t> sheet0, sheet1;
    // on the same run (the menus' arcade look): the game's font sheet
    // (game_font.h; empty: not made) and the title picture's frame
    // (title_picture.h; null: none), its own sheets as they were then
    std::vector<uint32_t> font;
    std::shared_ptr<m3::Scene> title;
    std::vector<uint16_t> title_sheet0, title_sheet1;
};
// pieces: called once (on this thread) as soon as the font and the title
// picture's frame are both taken (~frame 2000), long before the logo (4400):
// the first start's menus need them, not the logo
// frame: called each frame of the run (f of `at`, logo_frame), for a progress bar
// the game's part of that run's board (Cab603's: cab::logo_board, cab_prepare.h)
struct LogoBoard {
    std::function<void(m3::Model3&)> attach;   // before the load: the game's hooks on the board
    // a new EEPROM's first boot over (400 frames): set it up for a lone run
    // (false with err: its settings were not written), then powered on again;
    // empty: no first boot, the run goes on from the first power on
    std::function<bool(m3::Model3&, std::string& err)> first_boot;
};
bool run_to_logo(const LogoBoard& lb, const std::string& data, LogoSource& out, std::string& err, const std::function<void(LogoSource&)>& pieces = {},
                 const std::function<void(uint64_t f, uint64_t at)>& frame = {});
// a PNG to RGBA (0xAABBGGRR)
bool load_png(const std::string& path, std::vector<uint32_t>& rgba, int& w, int& h);

} // namespace ui
