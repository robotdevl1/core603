// Reads the Real3D's scene (viewports, culling nodes, models) into lists of
// triangles in view space, ready for the GPU. Our code; the formats as
// MAME 0.289's model3_v.cpp describes them (BSD-3-Clause, R. Belmont,
// Ville Linde). TECHNICAL.md 8.
#pragma once
#include "../../games/scud/scud_bowling.h"
#include "scene_extras.h"
#include <atomic>
#include <cstdint>
#include <unordered_map>
#include <memory>
#include <vector>

namespace m3 {
struct Real3D;

struct SceneVertex {
    float pos[3];      // view space (after the node matrices and the coordinate system)
    float uv[2];       // texels
    float shade;       // light intensity 0..1
    uint32_t color;    // polygon colour RGB (bits 0-23: R low), alpha byte = translucency 0..255
    uint32_t tex0;     // texture: x/32 (0-5), y/32 (6-10), log2 w/32 (11-13), log2 h/32 (14-16), format (17-19), page (20-21: 2-3 = a graft's sheets)
    uint32_t flags;    // bit 0 textured, 1 mirror U, 2 mirror V, 3 contour (alpha test), 4 colour modulation,
                       // 5 translucent, 6 texture alpha used, 8-12 light modifier (fog taken, 16 = all),
                       // 13/14 the filter blends across the texture's U/V edge,
                       // 15 specular, 16-17 shininess, 18-23 specular coefficient (0..63),
                       // 24 lit by the sun (not fixed shading, lighting on), 25 smooth shading,
                       // 26 texture inverted, 27 the light not capped at 1 (Step 1.5+),
                       // 28 lit (sun or fixed shading: the spotlight adds to its light),
                       // 29 translucency layer 1 (only the nearest of a pixel drawn)
    float normal[3];   // view space, unit, facing the eye's side (lighting per pixel)
    float probe[2];    // the sun's and the ambient light's scales (light along the track, TECHNICAL 5d; 1, 1 but on Scud courses' cars)
    uint32_t lights = 0;   // the viewport's point lights that reach this polygon (bit i: its light i; flame light)
};

struct SceneViewport {
    int priority;
    float x, y, w, h;               // on the 496x384 screen
    float sx, sy;                   // projection scales (x and y over w)
    float cx = 0;                   // NDC x straight ahead of the eye: an off-centre frustum (AT/MT's plates; TECHNICAL 5c "Off-centre frustums")
    float fog[3], fog_density, fog_start, fog_ambient; // fog = clamp(start + depth * density, 0, 1)
    float sun[3], sun_intensity, ambient;              // (for test printouts)
    // the spotlight (words 0x1D-0x21; TECHNICAL 5d "The spotlight drawn"): an
    // ellipse on the 496x384 screen (centre, radii), lighting lit polygons from
    // spot_start deep, full to start + extent, then falling; colour 0 = off
    float spot_x, spot_y, spot_rx, spot_ry, spot_start, spot_extent, spot_rgb[3];
    uint32_t first_opaque, opaque_count; // ranges in Scene::opaque (triangles: 3 vertices each)
    uint32_t first_alpha, alpha_count;   // ranges in Scene::alpha (drawn last to first)
    uint32_t first_light, light_count;   // point lights (Scene::point_lights) lighting this viewport
    bool course_map = false;             // PE's HUD map (or a Scud course's in its place) is drawn in it
};

// one model drawn: what it is (for matching the same one in the next
// picture: motion smoothing) and the matrix that took it to view space
struct SceneInstance {
    uint64_t key;           // viewport, culling node and model addresses
    float m[4][3];          // model -> view space (row vectors: p = v * m, row 3 the translation)
    uint32_t viewport;      // index in Scene::viewports
    uint32_t first_opaque, opaque_count, first_alpha, alpha_count;   // vertices
};

struct DomePack;

// One frame's course sections (stage 9): the static nodes in the ranges
// [lo, hi) the tree reaches from display list RAM, and the camera's world position
struct SectionRecord {
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    bool in(uint32_t a) const { for (auto& [lo, hi] : ranges) if (a >= lo && a < hi) return true; return false; }
    std::vector<uint32_t> nodes;
    std::vector<float> rel;           // 12 a node: its matrix relative to the camera (rows 0-2 linear, 3 translation)
    float cam[3] = {0, 0, 0};
    bool have_cam = false;
    // the lighting of the sections' viewport (TECHNICAL 15): its sun in world
    // space (through the camera), intensity, ambient, fog colour, density,
    // start and ambient (SceneLight)
    float light[11] = {};
    bool have_light = false;
    // kept from frame to frame (a pack run): each viewport's world sun and how
    // far it moves a frame on average; one moving more than 0.05 is animated
    struct VpSun {
        float sun[3] = {};
        uint64_t call = 0;
        double jump = 0;
        uint32_t frames = 0;
        bool animated() const { return frames >= 8 && jump / frames > 0.05; }
    };
    std::unordered_map<uint32_t, VpSun> vp_sun;
    uint64_t calls = 0;
    // objects (TECHNICAL 15, Scud's objects): with `objects` set, the static
    // nodes reached outside the ranges (below priority 3) too: node, matrix
    // relative to the camera (12 floats) and the node's own origin in world
    // space (3 floats; the cars' are dropped by it)
    bool objects = false;
    std::vector<uint32_t> obj_nodes;
    std::vector<float> obj_rel, obj_at;
};

struct Scene {
    std::vector<SceneVertex> opaque, alpha;
    std::vector<SceneViewport> viewports;
    std::vector<SceneInstance> instances;
    uint32_t models = 0, polygons = 0, nodes = 0;
    // the game's additions to the walk (scene_extras.h): nodes replaced or
    // swapped; null: the game's scene as it is
    const SceneExtras* extras = nullptr;
    // the dome or a Scud pack (TECHNICAL.md 12, 15): its sections come
    // through `extras` (the pack itself); this pointer is read for SB's toys
    // and the pack's light (core split steps 3b, 3c); textures on sheet pages 2-3
    const DomePack* dome = nullptr;
    std::shared_ptr<const DomePack> dome_hold;   // keeps a pack loaded in the window alive while this scene is shown
    bool dome_drawn = false;          // set by build: this frame had the dome
    // set by build when the pack has a sky layer (DomePack::sky_art): the
    // layer's x scroll for this camera, as the recorded game sets it
    // (0-511); -1 none
    int sky_x = -1;
    // a mirrored race (Scud's "reverse", TECHNICAL 15): the world's
    // viewports drawn flipped left to right, the HUD's (priority 3) not,
    // but for the course map, flipped about its own middle
    bool mirror = false;
    bool corners_blue = false;        // PE's course select: the corners around BEGINNER blue (DomeChoice)
    // culling-RAM ranges [lo, hi) not drawn this frame (our course select over
    // Daytona's: its checker, turning car and red bracket; TECHNICAL 15
    // "PE's course select: nodes, timer, badges, the car select's map")
    std::vector<std::pair<uint32_t, uint32_t>> hide;
    bool car_corners_blue = false;    // PE's car select: its frame blue (START held on SB grafted: a special car; scud_graft::Hook::special_asked)
    // objects of our own drawn with the dome's memories at world matrices (the
    // bowling pins, scud_bowling.h); the pack's recorded objects of node
    // `objects_hide` are then left out
    std::vector<bowling::Object> objects;
    uint32_t objects_hide = 0;
    // SUPER BEGINNER's toys (TECHNICAL 15): Daytona's cars' places (3 floats
    // each, by car number, 0 the player's); with a dome pack holding toys,
    // the AI cars found at these places are drawn as its recorded cars
    std::vector<float> toy_cars;   // 6 floats a car: x, y, z now, x, y, z a picture ago (bowling::car_places)
    std::vector<float> toy_lifts;  // 2 floats a car: Daytona's crash clip's lift now, a picture ago (bowling::car_lifts)
    // the player's car (0) drawn as this toy kind too (SB's special cars:
    // scud_graft::Hook::special_now; the pack's kinds 0 bus .. 3 rocket); -1 Daytona's own
    int player_toy = -1;
    // the rocket special boosting (scud_graft::Hook::boosting): its flame
    // drawn with it (DomePack::TOY_FLAME, a frame of it each picture)
    // the race is over (PE's game mode 0x105005 at 0x12 on: GOAL!, the
    // results): the goal's orbit round the player's toy pushed out (TECHNICAL 15)
    bool player_toy_goal = false;
    bool player_boost = false;
    // Scud's LED lap board on a grafted course (DomePack::board_now): the
    // player's laps done, plus one past half the lap (-1: the board as
    // recorded; scud_graft::Hook::lap_board), and the race's laps
    int board_done = -1, board_laps = 0;
    uint64_t board_frame = 0;
    // the player's car (Daytona's car 0; TECHNICAL 5d "The player's car
    // shadow"): x, y, z now and a picture ago (bowling::car_places, 1 car);
    // empty: not known (Scud Race itself, .pic snapshots); with
    // scene_car_shadow its body gets the shadow the game gives the AI cars
    std::vector<float> player_car;
    // point lights (flame light, TECHNICAL 5d): 8 floats each, view space
    // position, radius, colour (intensity in it), 0; per viewport ranges
    std::vector<float> point_lights;
    void build(const Real3D& r, int dump_polys = 0);  // dump_polys: print the first N polygon headers
    // the tree walked for its sections only (no polygons made)
    static void record(const Real3D& r, SectionRecord& rec);
};

// How textures take their polygon's colour (TECHNICAL.md 5 "Decals"): true
// (the default) every textured polygon is tinted, as Supermodel draws them;
// false MAME's rule (contour polygons, and others with word 3 bit 7). Set
// once at start (cab603 / cab603_headless --mame-tint).
extern bool scene_tint_all;

// The player's car shadow (the setting "Car shadow"; TECHNICAL 5d): Daytona
// draws its own shadow model under every AI car but none under the player's;
// true (the default) puts the same one under the player's car too.
extern std::atomic<bool> scene_car_shadow;   // (set by the window's thread)

// Light along the track (the setting "Baked light"; TECHNICAL 5d): on a Scud
// course, cars take the light baked in the pack where they are (dark in
// tunnels, half lit under bridges); false: Step 1's light alone.
extern std::atomic<bool> scene_baked_light;   // (set by the window's thread)
// true: on a Scud pack's course the flames are point lights for the cars and
// scenery near them (TECHNICAL 5d "Flame light")
extern std::atomic<bool> scene_flame_light;   // (set by the window's thread)

// debug (stage 9 study): count the static nodes reached from display list RAM (viewport's first node << 32 | node -> frames)
void scene_sections(std::unordered_map<uint64_t, uint32_t>* out);

// Motion smoothing (TECHNICAL.md 5b): the picture a fraction t (0..1) of the
// way from prev to cur. Each model of cur found in prev is moved by
// inverse(its matrix now) * lerp(its matrix then, now, t); models new in cur,
// and viewports whose camera cut (most models jumping), stay where cur has
// them. Returns false when nothing moves (draw cur itself).
bool scene_between(const Scene& prev, const Scene& cur, float t, Scene& out);

} // namespace m3
