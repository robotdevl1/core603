// Reads the Real3D's scene (viewports, culling nodes, models) into lists of
// triangles in view space, ready for the GPU. Our code; the formats as
// MAME 0.289's model3_v.cpp describes them (BSD-3-Clause, R. Belmont,
// Ville Linde). TECHNICAL.md 8.
#pragma once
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
    uint32_t tex0;     // texture: x/32 (0-5), y/32 (6-10), log2 w/32 (11-13), log2 h/32 (14-16), format (17-19), page (20-21: 2-3 = a graft's sheets);
                       // 22 its paint and glass reflect (REFLECTS), 23 ground that may be wet (WET_GROUND),
                       // 24 a microtexture up close (MICRO), 25-27 its number, 28-29 its least level
    uint32_t flags;    // bit 0 textured, 1 mirror U, 2 mirror V, 3 contour (alpha test), 4 colour modulation,
                       // 5 translucent, 6 texture alpha used,
                       // 7 of a caster of live shadows (takes none itself: Scene::shadow), 8-12 light modifier (fog taken, 16 = all),
                       // 13/14 the filter blends across the texture's U/V edge,
                       // 15 specular, 16-17 shininess, 18-23 specular coefficient (0..63),
                       // 24 lit by the sun (not fixed shading, lighting on), 25 smooth shading,
                       // 26 texture inverted, 27 the light not capped at 1 (Step 1.5+),
                       // 28 lit (sun or fixed shading: the spotlight adds to its light),
                       // 29 translucency layer 1 (only the nearest of a pixel drawn),
                       // 30 water (WATER_SURFACE; without Scene::water: hides nothing under it), 31 seen through it (WATER_UNDER): Scene::water
    float normal[3];   // view space, unit, facing the eye's side (lighting per pixel)
    float probe[2];    // the sun's and the ambient light's scales (light along the track, TECHNICAL 5d; 1, 1 but on Scud courses' cars)
    uint32_t lights = 0;   // the viewport's point lights that reach this polygon (bit i: its light i; flame light)
    float lod = 0;         // textured: the board's texture level at distance w is log2(w * w / lod) (TECHNICAL 5x, 5y)
};

struct SceneViewport {
    int priority;
    float x, y, w, h;               // on the 496x384 screen
    float sx, sy;                   // projection scales (x and y over w)
    float cx = 0;                   // NDC x straight ahead of the eye: an off-centre frustum (AT/MT's plates; TECHNICAL 5c "Off-centre frustums")
    float cy = 0;                   // the same up and down: NDC y (down) of straight ahead
    float fog[3], fog_density, fog_start, fog_ambient; // fog = clamp(start + depth * density, 0, 1)
    float sun[3], sun_intensity, ambient;              // (for test printouts)
    // the spotlight (words 0x1D-0x21; TECHNICAL 5d "The spotlight drawn"): an
    // ellipse on the 496x384 screen (centre, radii), lighting lit polygons from
    // spot_start deep, full to start + extent, then falling; colour 0 = off
    float spot_x, spot_y, spot_rx, spot_ry, spot_start, spot_extent, spot_rgb[3];
    // the spotlight's colour on fog (word 0x20 bits 8-10, one bit each: 4 red,
    // 2 green, 1 blue; 0 = off) and how strongly (word 0x24 bits 16-23)
    uint32_t fog_spot = 0;
    float fog_spot_level = 0;
    uint32_t first_opaque, opaque_count; // ranges in Scene::opaque (triangles: 3 vertices each)
    uint32_t first_alpha, alpha_count;   // ranges in Scene::alpha (drawn last to first)
    uint32_t first_light, light_count;   // point lights (Scene::point_lights) lighting this viewport
    // bloom: from which luma self-lit colours glow here (0: the renderer's
    // own threshold; negative: nothing in this viewport glows, a HUD's); a
    // game's, set in SceneExtras::built (TECHNICAL 5d "A game's own bloom")
    float glow_self = 0;
    bool course_map = false;             // PE's HUD map (or a Scud course's in its place) is drawn in it
};

// Water drawn with moving ripples (TECHNICAL 5e "The water pass"): off unless a
// game sets it (SceneExtras::built). Its polygons (translucent, layer 0, flat,
// seen from above) have flags WATER_SURFACE and their place on the lake (x, z,
// in units) in the vertices' `probe`; whole viewports of opaque polygons under
// the water may have WATER_UNDER, and keep their own strength (under).
constexpr uint32_t WATER_SURFACE = 1u << 30, WATER_UNDER = 1u << 31;
struct SceneWater {
    bool on = false;
    float time = 0; // seconds; scene_between goes between
    float axis_x[3] = {}, axis_z[3] = {}, up[3] = {}; // the lake's axes and its normal, view space, unit
    float sun[3] = {}; // towards the sun, view space, unit
    float body[3] = {}; // the water's own colour
    float texture = 0; // how much of the polygons' own picture is in it (0..1)
    float wave = 1, slope = 0, speed = 0; // the ripples: the longest wave (units), their steepness and speed
    float reflect_down = 0, reflect_far = 1; // how much is reflected: looking straight down, at a grazing angle
    float under = 1; // how strongly what is marked WATER_UNDER shows (0..1)
    float glint = 0; // the sun's glints
};

// one model drawn: what it is (for matching the same one in the next
// picture: motion smoothing) and the matrix that took it to view space
struct SceneInstance {
    uint64_t key;           // viewport, culling node and model addresses
    float m[4][3];          // model -> view space (row vectors: p = v * m, row 3 the translation)
    uint32_t viewport;      // index in Scene::viewports
    uint32_t first_opaque, opaque_count, first_alpha, alpha_count;   // vertices
    uint32_t first_hidden = 0, hidden_count = 0;   // in Scene::hidden
    bool caster = false;    // drawn into the live shadows' map (Scene::shadow)
    bool reflects = false;  // its paint and glass reflect the surroundings (Scene::reflections)
    bool dry = false;       // no part of it is ground (a car): Scene::mark_wet
    bool followed = false;  // what the eye follows (the player's car): never smeared by motion blur (Scene::blurred)
};

// Motion blur (TECHNICAL 5t): where things were a board's picture before
// (scene_between with `motion`): view space now -> then (row vectors: p * m)
struct SceneMotion {
    bool on = false;           // known: no camera cut
    float camera[4][3] = {};   // still scenery's
    struct Mover { uint32_t instance; float back[4][3]; };
    std::vector<Mover> movers; // what moves otherwise: cars; what the eye follows stands still
    std::vector<uint32_t> streaks;   // instances: sparks, drawn as streaks already (their smear is in the picture): still on the screen
};

// Live shadows (TECHNICAL 5k): off unless a game sets them (SceneExtras::built)
// and marks what casts (its cars): Scene::mark_caster. One sun for all, in the
// eye space the full-width viewports below the HUD's share.
constexpr uint32_t SHADOW_CASTER = 1u << 7;
constexpr uint32_t REFLECTS = 1u << 22, WET_GROUND = 1u << 23, MICRO = 1u << 24;   // (in tex0)
constexpr int SHADOW_FEET = 10;   // (model.frag's too)
struct SceneShadow {
    int level = 0;           // 0 none, 1 on, 2 high (the map's size, the filter); kept from picture to picture
    bool on = false;         // this picture has casters
    float world[4][3] = {};  // world -> view space (row vectors: p = v * m, row 3 the translation)
    float sun[3] = {};       // towards the sun, world space
    float strength = 0;      // how much of the light it takes (0..1)
    float contact = 0;       // the light lost right under a caster, whatever the sun: soft, over its foot
    // where casters stand (the first SHADOW_FEET are drawn): the middle on the ground, the unit axes across and along, half its size each way; world space
    // (soft: its edge's width and its height, 1 a car's; pale: how much of its sun's shadow is missing, 0..1, for a caster high over the ground)
    struct Foot { float at[3], side[3], along[3], half[2]; float soft = 1, pale = 0; };
    std::vector<Foot> feet;
    float range = 0;         // gone at this depth from the eye (units)
    float unit = 1;          // the game's units in a metre: the shadows' own lengths (soft edges, the map's least width, the height a caster counts to; Foot::soft, least and bias) are metres
    float least = 24;        // the map is never narrower (metres): an edge would turn sharp when a caster is alone
    float bias = 0.01f;      // a caster less than this above a place does not shade it (metres): more where casters take shadows themselves
    bool self_lit = true;    // level self-lit polygons take it too, where there are feet (a road drawn so; not a lake)
    int below = 3;           // only viewports of a priority below this take it (the HUD's, or another frustum's, do not)
};

// A wet road (TECHNICAL 5u; wet.cpp): off unless a game sets it (SceneExtras::built),
// marks its cars SceneInstance::dry and calls Scene::mark_wet
struct SceneWet {
    bool on = false;
    float amount = 1;                                              // how wet (0..1)
    float world[4][3] = {};                                        // world -> view space, y up (as SceneShadow's)
    float level[3] = {0.75f, 0.82f, 0.9f}, up[3] = {0.4f, 0.55f, 0.8f};   // the sky where the picture does not show it: level with the eye, straight up
};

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

// Scroll fog (docs/TECHNICAL 5 "Scroll fog"): a fog colour laid over the tile
// layers below the 3D, inside one viewport's rectangle: fades, flashes, and
// the fog a spotlight shows in. alpha 0: none this picture
struct ScrollFog {
    float alpha = 0;
    float x = 0, y = 0, w = 0, h = 0;                       // on the 496x384 screen
    float rgb[3] = {}, spot_rgb[3] = {};                    // the fog's colour; added at the spotlight's centre
    float spot_x = 0, spot_y = 0, spot_rx = 1, spot_ry = 1; // its ellipse (as SceneViewport's)
};
// One picture's from every viewport walked, drawn or empty
struct FogViewport {
    SceneViewport v;
    float scroll, scroll_attenuation;   // words 0x20 and 0x24, bits 0-7
};
ScrollFog scroll_fog_of(const std::vector<FogViewport>& vps);

// a headlight's way (view space, unit) in a point light's last float: folded on an octahedron, 12 bits each, + 1 (0: shines all round)
float spot_way(const float way[3]);
void spot_unpack(float packed, float way[3]);   // and back (as model.frag does)

struct Scene {
    ScrollFog scroll_fog;
    std::vector<SceneVertex> opaque, alpha;
    // opaque polygons turned away from the eye (places only), where the game asks for them (SceneExtras::keep_hidden):
    // never in the picture, but a caster's cast its shadow too
    std::vector<SceneVertex> hidden;
    std::vector<SceneViewport> viewports;
    std::vector<SceneInstance> instances;
    uint32_t models = 0, polygons = 0, nodes = 0;
    float unit = 1;   // the game's units in a metre (Real3D::units_per_metre): the limits of scene_between
    // the game's additions to the walk (scene_extras.h): nodes replaced or
    // swapped, cars' nodes, the eye; its object for this picture (with the
    // inputs it took from the board), kept with the scene and reused; null:
    // the game's scene as it is
    std::shared_ptr<SceneExtras> extras;
    // a mirrored race (Scud's "reverse", TECHNICAL 15): the world's
    // viewports drawn flipped left to right, the HUD's (priority 3) not,
    // but for the course map, flipped about its own middle: the viewport
    // holding culling node map_node (0 none; Daytona's PE_MAP_NODE)
    bool mirror = false;
    // 0xRRGGBB: what shows where the 3D draws nothing, in place of the tile layers below it
    // (set by the game's hooks while the scene is built); 0: those layers, as the board
    uint32_t backdrop = 0;
    uint32_t map_node = 0;
    // VROM models drawn in another colour (model, 0xRRGGBB as the polygon's
    // colour word): Daytona's select corners blue (PE_SELECT_CORNERS,
    // PE_CAR_CORNERS; DomeChoice, scud_graft::Hook::special_asked)
    std::vector<std::pair<uint32_t, uint32_t>> recolour;
    // culling-RAM ranges [lo, hi) not drawn this frame (our course select over
    // Daytona's: its checker, turning car and red bracket; TECHNICAL 15
    // "PE's course select: nodes, timer, badges, the car select's map")
    std::vector<std::pair<uint32_t, uint32_t>> hide;
    // point lights (SceneExtras::lights; Scud's flames, TECHNICAL 5d): 8 floats each, view space
    // position, radius, colour (intensity in it), 0 or, for a headlight, spot_way; per viewport ranges
    std::vector<float> point_lights;
    SceneWater water;
    SceneShadow shadow;
    SceneMotion motion;
    void mark_caster(SceneInstance& in, bool takes = false);   // it casts, and takes no live shadow (takes: it does, its own too; SceneShadow::bias) (after the walk)
    // reflections in the cars' paint and glass (TECHNICAL 5s; reflect.cpp): off unless a game
    // asks for them (SceneExtras::built) and marks its cars, whatever its shadows
    bool reflections = false;
    // motion blur is on (the shells set it before a walk): a game then marks what
    // the eye follows in SceneExtras::built (SceneInstance::followed; TECHNICAL 5t)
    bool blurred = false;
    struct Sky { float level[3] = {0.75f, 0.85f, 1.0f}, up[3] = {0.12f, 0.3f, 0.85f}; };
    Sky reflect_sky;   // what they show over the picture's top edge: level with the eye, straight up (a clear day's, unless the game says)
    void mark_reflects(SceneInstance& in);   // (after the walk)
    SceneWet wet;
    void mark_wet();   // the ground, once wet is set and the cars are marked dry (after the walk)
    void build(const Real3D& r, int dump_polys = 0);  // dump_polys: print the first N polygon headers
    // the tree walked for its sections only (no polygons made)
    static void record(const Real3D& r, SectionRecord& rec);
};

// How textures take their polygon's colour (TECHNICAL.md 5 "Decals"): true
// (the default) every textured polygon is tinted, as Supermodel draws them;
// false MAME's rule (contour polygons, and others with word 3 bit 7). Set
// once at start (cab603 / cab603_headless --mame-tint).
extern bool scene_tint_all;

// a node of `mem` walked alone at m12 (12 floats: rows 0-2 linear, 3 the
// translation; world space), both sides of every polygon: its vertices
// into s.opaque / s.alpha (cleared first); bake: 16
// floats a polygon appended (4 places, the face normal, vertices; a game's
// light bake counts polygons alike when drawing, Substitute::Item::light)
void walk_node(const Real3D& mem, uint32_t node, const float* m12, Scene& s, std::vector<float>* bake = nullptr);

// debug (stage 9 study): count the static nodes reached from display list RAM (viewport's first node << 32 | node -> frames)
void scene_sections(std::unordered_map<uint64_t, uint32_t>* out);

// Motion smoothing (TECHNICAL.md 5b): the picture a fraction t (0..1) of the
// way from prev to cur. Each model of cur found in prev is moved by
// inverse(its matrix now) * lerp(its matrix then, now, t); models new in cur,
// and viewports whose camera cut (most models jumping), stay where cur has
// them. Returns false when nothing moves (draw cur itself).
// motion: out.motion is filled too (motion blur), and t = 1 is worked out like any other.
bool scene_between(const Scene& prev, const Scene& cur, float t, Scene& out, bool motion = false);

} // namespace m3
