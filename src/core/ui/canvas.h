// The front end's drawing: text (Outfit, packed into an atlas with
// stb_truetype at the window's scale), rounded panels with soft shadows,
// images from the atlas (the game's logo) and the animated background.
// Builds a UiFrame of triangles for VkRenderer. Our code.
#pragma once
#include "../video/vk_renderer.h"
#include "game_font.h"
#include <cstdint>
#include <string>
#include <vector>

namespace ui {

// text styles; sizes in pixels at 1080 lines (scaled with the window)
enum Style { TITLE, HEADING, ITEM, BODY, SMALL, CAPTION, KEY, STYLE_COUNT };

struct Color {
    float r, g, b, a;
    constexpr Color(float r_ = 1, float g_ = 1, float b_ = 1, float a_ = 1) : r(r_), g(g_), b(b_), a(a_) {}
    Color alpha(float k) const { return Color(r, g, b, a * k); }
    static constexpr Color hex(uint32_t rgb, float a = 1) {
        return Color(float((rgb >> 16) & 255) / 255.0f, float((rgb >> 8) & 255) / 255.0f, float(rgb & 255) / 255.0f, a);
    }
};

enum Align { LEFT, CENTER, RIGHT };

// the game font's sizes (Canvas::game_text): its pixels at 1080 lines
enum GameSize { GAME_HINT = 2, GAME_ROW = 3, GAME_BIG = 5 };

struct Image { float u0 = 0, v0 = 0, u1 = 0, v1 = 0; int w = 0, h = 0; bool ok = false; };

class Canvas {
public:
    // fonts are built into the program (assets/fonts, embedded at build time)
    bool init(std::string& err);
    // the logo in RGBA (0xAABBGGRR); may be empty (a text logo is drawn instead)
    void set_logo(const std::vector<uint32_t>& rgba, int w, int h);
    // more pictures for the atlas (Scud's course photos and cards), drawn
    // from `pictures` in the same order; pixel art is doubled (Scale2x) first.
    // An empty list takes them out. A picture that does not fit is not ok.
    struct Picture { std::vector<uint32_t> rgba; int w = 0, h = 0; bool pixel_art = false; };
    void set_pictures(std::vector<Picture> p);
    std::vector<Image> pictures;
    // the title picture (title_picture.h), drawn for this window's size (a
    // bigger one is scaled down to what the atlas holds); empty: none. Lay out after.
    // layers: that many pictures w x h, one under the other, front to back.
    // With a light pattern: a split picture over moving water (ArcadeLook::title_split)
    void set_title(std::vector<uint32_t> rgba, int w, int h, TitleLight light = {}, const TitleWater& water = {}, int layers = 1);
    // the split picture for the renderer (set_ui_title), once each time it is new
    bool take_title(std::vector<uint32_t>& rgba, int& w, int& h, int& layers);
    void title_image(float alpha = 1.0f);   // over the whole window, its water at this frame's time
    Image title;
    Image strip;   // the game font's strip (GameFont::strip), at its own pixels
    int title_w() const { return title_sw; }
    int title_h() const { return title_sh; }

    // the game's font (game_font.h; empty: none, the text then drawn in
    // Outfit). Sizes are multiples of the 8x16 font's pixels at 1080 lines
    // (GAME_HINT 2, GAME_ROW 3, GAME_BIG 5). An 8x16 font: made whole for the
    // window (3 at 1080: 2 at 720, 6 at 2160) and drawn without smoothing; a
    // game's own font (its cell, colours, advances): its line that high times
    // its font_line, scaled smoothly. Lay out after.
    void set_game_font(GameFont f);
    bool game_font_ok() const { return game_sheet[0].ok; }
    int game_k(int mult) const;   // the window pixels a font pixel is at that size (an 8x16 font's)
    float game_text(int mult, float x, float y, const std::string& utf8, Color c, Align al = LEFT);
    float game_measure(int mult, const std::string& utf8) const;
    float game_line_h(int mult) const;
    // a character's width for laying out (an 8x16 font's cell: 8 x game_k; a
    // font with advances: its capitals' mean)
    float game_cw(int mult) const;
    // a thin rule's thickness that goes with the text (an 8x16 font's pixel)
    float game_rule(int mult) const;
    // the font's letters of their own widths (text measured, not counted)
    bool game_proportional() const { return game_font_ok() && !game_src.adv.empty(); }
    // the longest start of the text that fits in that width
    std::string game_fit(int mult, const std::string& utf8, float width) const;
    // words wrapped to lines no wider than that
    std::vector<std::string> game_wrap(int mult, const std::string& utf8, float width) const;
    // the window size: re-packs the atlas when the scale changes; true when
    // the atlas must be sent to the renderer again
    bool layout(int width, int height);
    const std::vector<uint32_t>& atlas() const { return atlas_px; }
    int atlas_w() const { return AW; }
    int atlas_h() const { return atlas_used_h; }

    void begin(float time);
    m3::UiFrame& frame() { return out; }

    float W() const { return float(width); }
    float H() const { return float(height); }
    float s() const { return scale; }      // pixels per reference pixel (1080 lines)

    // a multiplier on every colour's alpha (fades)
    float fade = 1.0f;
    // what is drawn from now on cut to the band y0..y1 (a scrolling list's
    // panel: its rows slide out at the edges); clip_off() (and begin) ends it
    void clip_y(float y0, float y1) { clip_on = true; clip_y0 = y0; clip_y1 = y1; }
    void clip_off() { clip_on = false; }

    void background(float alpha = 1.0f);
    void rect(float x, float y, float w, float h, Color c, float radius = 0, float border = 0);
    void rect_v(float x, float y, float w, float h, Color top, Color bottom, float radius = 0);
    void rect_h(float x, float y, float w, float h, Color left, Color right, float radius = 0);
    void shadow(float x, float y, float w, float h, float radius, float blur, Color c);
    // a straight line with round ends, w wide; feather: its edge's softness (a glow: several pixels)
    void line(float x0, float y0, float x1, float y1, float w, Color c, float feather = 0.6f);
    void circle(float cx, float cy, float r, Color c) { rect(cx - r, cy - r, 2 * r, 2 * r, c, r); }
    void image(const Image& im, float x, float y, float w, float h, Color tint = Color());
    // a part of it: fu0, fv0 - fu1, fv1 in 0..1 of the image (fu0 > fu1: flipped left to right)
    void image_part(const Image& im, float x, float y, float w, float h, float fu0, float fv0, float fu1, float fv1, Color tint = Color());
    // nearest-filtered (a game's pixels kept); fu0 > fu1: flipped left to right
    void image_px(const Image& im, float x, float y, float w, float h, Color tint = Color(), float fu0 = 0, float fu1 = 1);
    // the arcade picture's 4:3 area in this frame (output pixels; set by the
    // window from VkRenderer::game_area): x, y its top left, k output pixels
    // a game pixel. game_image / game_rect draw at the game's 496x384 pixels
    // there, images nearest-filtered, so they look like the tile layers
    // (our course select over Daytona's, TECHNICAL 15)
    struct GameArea { float x = 0, y = 0, k = 1; } game_area;
    void game_image(const Image& im, float gx, float gy, float gw, float gh, Color tint = Color(), bool flip = false);
    void game_rect(float gx, float gy, float gw, float gh, Color c);
    // a part of the image (fu, fv in 0..1; fu0 > fu1 flipped), at the game's pixels
    void game_image_part(const Image& im, float gx, float gy, float gw, float gh, float fu0, float fv0, float fu1, float fv1, Color tint = Color());
    // the game's 8x16 font at any scale (k window pixels a font pixel),
    // nearest-filtered: text at the game's pixels (x, y in the window)
    float game_text_at(float x, float y, float k, const std::string& utf8, Color c, Align al = LEFT);
    // text: y is the top of the line box; returns the advance
    float text(Style st, float x, float y, const std::string& utf8, Color c, Align al = LEFT, float tracking = 0);
    float measure(Style st, const std::string& utf8, float tracking = 0) const;
    float line_h(Style st) const;
    // a keyboard key or pad button drawn as a key cap; returns its width
    float keycap(float x, float y, const std::string& label, Color c, float h = 0);

    Image logo;
    bool logo_ok() const { return logo.ok; }

private:
    struct Glyph { float x0, y0, x1, y1, u0, v0, u1, v1, adv; bool ok; };
    struct Face { std::vector<Glyph> glyphs; std::vector<int> map; float ascent, descent, size; int font; };
    const Glyph* glyph(const Face& f, uint32_t cp) const;
    void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Color c, uint32_t mode,
              float hw = 0, float hh = 0, float radius = 0, float feather = 0, float border = 0);
    void quad4(const float* xy, const float* uv, const Color* c, uint32_t mode, float hw, float hh, float radius, float feather, float border);
    uint32_t pack(Color c) const;

    bool pack_atlas();             // at `scale`, AW wide; false when a piece had no room
    int AW = 2048;                 // the atlas's width: 4096 when 2048 has no room for it all (4K)
    std::vector<uint32_t> atlas_px;
    int atlas_used_h = 0;
    int width = 0, height = 0;
    float scale = 0;
    bool atlas_stale = true;   // set_logo, set_title, ...: the atlas packed again at the next layout
    Face faces[STYLE_COUNT];
    std::vector<uint32_t> logo_src;
    int logo_sw = 0, logo_sh = 0;
    std::vector<Picture> picture_src;
    std::vector<uint32_t> title_src;
    int title_sw = 0, title_sh = 0;
    TitleLight title_light;    // empty: the title is a whole picture
    TitleWater title_water;
    int title_layers = 1;
    static constexpr int SPLIT_W = 2560;   // (three layers: 44 MB at 16:9)
    std::vector<uint32_t> title_split;
    bool title_split_new = false;
    int light_x = -1, light_y = 0;   // the pattern in the atlas, inside its border (texels); -1: not there
    GameFont game_src;   // an 8x16 font with our row added (game_sheet_with_own)
    static constexpr int GAME_SIZES = 3;
    Image game_sheet[GAME_SIZES];
    int game_ks[GAME_SIZES] = {1, 1, 1};
    // each size in the atlas: the sheet's columns and rows there, a cell's
    // pixels (cpw x cph, a gap of `gap` round each), font pixels to window pixels
    struct GameCells { int cols = GAME_FONT_COLS, rows = 0, cpw = 0, cph = 0, gap = 0; float f = 1; };
    GameCells game_cells[GAME_SIZES];
    int game_slot_of(int mult) const;
    float game_adv(int slot, uint8_t code) const;   // a glyph's advance at that size, whole pixels
    uint8_t game_code(uint32_t cp) const { return game_font_code(cp, game_src.ascii); }
    m3::UiFrame out;
    float time = 0;
    bool clip_on = false;
    float clip_y0 = 0, clip_y1 = 0;
};

// easing for animations
inline float ease_out(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1 - (1 - t) * (1 - t) * (1 - t); }
inline float ease_in_out(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t < 0.5f ? 4 * t * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) * (-2 * t + 2) / 2; }
// moves v towards target with a rate (1/s), frame-rate independent
float approach(float v, float target, float rate, float dt);

} // namespace ui
