// Real3D scene walk (see scene.h). Row-vector convention: p = v * M.
#include <chrono>
#include "scene.h"
#include "../../games/daytona/dome.h"
#include "../../games/daytona/light_bake.h"
#include "../board/real3d.h"
#include <cmath>
#include <cstring>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

namespace m3 {

namespace {
struct Mat { float m[4][4]; };

Mat identity() { Mat r{}; for (int i = 0; i < 4; i++) r.m[i][i] = 1; return r; }
Mat mul(const Mat& a, const Mat& b) {
    Mat r{};
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    return r;
}
inline float f32(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }

// inverse of an affine row-vector matrix (rows 0-2 linear, row 3 translation)
bool affine_inv(const Mat& m, Mat& o) {
    const float (*a)[4] = m.m;
    float c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1], c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2], c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    float det = a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02;
    if (!(std::fabs(det) > 1e-20f)) return false;
    o = identity();
    o.m[0][0] = c00 / det; o.m[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) / det; o.m[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / det;
    o.m[1][0] = c01 / det; o.m[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / det; o.m[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) / det;
    o.m[2][0] = c02 / det; o.m[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) / det; o.m[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / det;
    for (int j = 0; j < 3; j++) o.m[3][j] = -(a[3][0] * o.m[0][j] + a[3][1] * o.m[1][j] + a[3][2] * o.m[2][j]);
    return true;
}

// the world position of the eye of a world -> view matrix (row vectors:
// view = world * m): the point that lands on the origin, -t * inverse(R)
void camera_pos(const Mat& m, float out[3]) {
    const float (*a)[4] = m.m;
    float c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1], c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2], c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    float det = a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02;
    if (!(std::fabs(det) > 1e-20f)) { out[0] = out[1] = out[2] = 0; return; }
    float inv[3][3] = {
        {c00 / det, (a[0][2] * a[2][1] - a[0][1] * a[2][2]) / det, (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / det},
        {c01 / det, (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / det, (a[0][2] * a[1][0] - a[0][0] * a[1][2]) / det},
        {c02 / det, (a[0][1] * a[2][0] - a[0][0] * a[2][1]) / det, (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / det}};
    for (int j = 0; j < 3; j++) out[j] = -(a[3][0] * inv[0][j] + a[3][1] * inv[1][j] + a[3][2] * inv[2][j]);
}

// a direction (row vector) through a matrix's 3x3 part, made unit length
static void sun_to(const float in[3], const Mat& m, float out[3]) {
    float o[3];
    for (int j = 0; j < 3; j++) o[j] = in[0] * m.m[0][j] + in[1] * m.m[1][j] + in[2] * m.m[2][j];
    float len = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
    for (int j = 0; j < 3; j++) out[j] = len > 0 ? o[j] / len : 0;
}

// stage 9 study (scene_sections): the static nodes each frame's tree reaches
// from display list RAM: key = the viewport's first node << 32 | node, value = frames seen
std::unordered_map<uint64_t, uint32_t>* sections_out = nullptr;

// SUPER BEGINNER's toys a picture or a few ago (TECHNICAL 15 "Toys kept"):
// each car's world matrix when its toy was last drawn, less its place then
namespace {
struct ToyMemo { float m[12]; uint32_t build = 0; bool ok = false; };
ToyMemo toy_memo[64];
uint32_t toy_build = 0;   // pictures built (Scene::build)
// the player's toy (SB's specials) in view space at its last picture, less
// the camera shift (Walker::viewport): where Daytona's own camera has it
float player_toy_at[3] = {0, 0, 0};
uint32_t player_toy_build = ~0u;
bool player_toy_pushed = false;   // this viewport's eye pushed out from the player's toy (the goal's orbit): it is never hidden
// viewports (their first nodes) found holding the player's car, this picture
// and the last: PE's fence range is not given to a pack there (the Hornet's
// parts are loaded into it: bug 23, TECHNICAL 15 "The Hornet's body on Scud's courses")
uint32_t car_tops[2][4] = {};
constexpr uint32_t TOY_KEEP = 8;      // pictures a car the game left out keeps its toy
constexpr float TOY_KEEP_NEAR = 40;   // ... within this of the eye
constexpr float TOY_BODY_UP = 0.16f;  // Daytona's car body: this far above its place (+ a crash clip's lift)
constexpr float TOY_BODY_ASIDE = 0.08f;   // ... within this in x, z: an AI car's (<= 0.06, in a flip; smoke at the body's height from 0.118)
constexpr float TOY_BODY_ASIDE_0 = 0.13f; // the player's (its body shakes 0.1 aside; smoke from 0.165)
constexpr float TOY_BODY_NEAR = 0.1f;     // ... and in height

// The player's car shadow (TECHNICAL 5d): the game's own shadow node, learnt
// from the AI cars' (a display-list node whose matrix is the car's with its
// y row flattened), and how flat; `shadow_vrom` the memories it was seen in
uint32_t shadow_child = 0;
// light along the track (TECHNICAL 5d "Light along the track"): a probe's sun
// and sky seen to the car's sun and ambient scales. Sky is measured against
// an open road's (about half the sky: walls, banks, hills); the sun's
// blocking leaves `fill` of it (bounced light), as on the scenery's own
// baked shadows (2b); the ambient keeps a floor (a tunnel dark, not black)
constexpr float PROBE_FILL = 0.3f;   // a covered place keeps this much of the sun's light (bounced light)
constexpr float AI_GLASS_TEXELS = 70.0f;   // the AI cars' glass: texels a model unit (TECHNICAL 5 "The AI cars' windows")
float probe_floor() {
    static const float f = getenv("M3_PROBE_FLOOR") ? float(atof(getenv("M3_PROBE_FLOOR"))) : 0.35f;   // debug: tuning
    return f;
}
float probe_fill() {
    static const float f = getenv("M3_PROBE_FILL") ? float(atof(getenv("M3_PROBE_FILL"))) : PROBE_FILL;   // debug: tuning
    return f;
}
// a scenery vertex's (baked at the vertex, over its own side: an open
// wall sees half the sky) and a car's (its probes'), alike since the
// scenery has its own shadows (2b): a covered place keeps `fill` of the sun
void scenery_scales(float sun, float sky, float& sun_k, float& amb_k) {
    const float open = std::min(1.0f, sky / 0.5f);
    sun_k = probe_fill() + (1.0f - probe_fill()) * sun;
    amb_k = probe_floor() + (1.0f - probe_floor()) * open;
}
void probe_scales(float sun, float sky, float& sun_k, float& amb_k) { scenery_scales(sun, sky, sun_k, amb_k); }
float shadow_flat = 0.1f;
const uint32_t* shadow_vrom = nullptr;

// within 0.5 (x, z) of the stretch a car went along since the last picture
// (c: x, y, z now, then a picture ago; the display list may place it at
// either end), from 2 below to 8 above
bool near_stretch(const float* c, const float* t) {
    const float* l = c + 3;
    const float dx = c[0] - l[0], dz = c[2] - l[2], len2 = dx * dx + dz * dz;
    float u = len2 > 1e-6f ? ((t[0] - l[0]) * dx + (t[2] - l[2]) * dz) / len2 : 1.0f;
    u = std::clamp(u, 0.0f, 1.0f);
    const float px = l[0] + u * dx - t[0], pz = l[2] + u * dz - t[2];
    // up to 8 above: a flipped car's body rises ~3.6 over its place at
    // 310 km/h (bug 15: the tank's hit lost the toy in the air)
    const float dy = t[1] - c[1];
    return px * px + pz * pz < 0.25f && dy > -2.0f && dy < 8.0f;
}
}

struct Walker {
    const Real3D* rp;   // the memories being walked (a graft switches them, stage 9 study)
    Scene& s;
    Mat stack[64];
    int sp = 0;
    int list_depth = 0;
    int node_depth = 0;
    uint32_t matrix_base = 0;
    // Step 1.5+ culling nodes can move the textures of everything below them
    // (word 2 bit 15: x cells bits 7-12, y cells bits 0-4, page flip bit 14),
    // so one model shows different parts of a sheet (Daytona 2's hint panels).
    // Learnt from Supermodel's New3D (read, not copied); MAME lacks it.
    uint32_t tex_off_x = 0, tex_off_y = 0, tex_off_page = 0;
    Mat coord{};                 // the viewport's coordinate system (matrix 0)
    float light[3] = {0, 0, 0};
    float light_intensity = 0, ambient = 0;
    SceneViewport cur_vp{};      // the viewport being walked (its fog, for Scene::record)
    SceneViewport* live_vp = nullptr;   // the same, being filled (a Scud pack's lighting put in by draw_dome)
    uint32_t vp_addr = 0, vp_pri = 0, node_addr = 0;   // for the instances' keys
    int dump_polys = 0;
    bool in_static = false;      // below a node in culling RAM (stage 9)
    uint32_t top_node = 0;       // the viewport's first node (stage 9 study)
    uint32_t path[64] = {};      // the nodes walked down to here, by depth (debug M3_PRINT_PATH)
    const Real3D* own_rp = nullptr;   // the frame's own memories (rp differs inside the dome)
    // the dome (stage 9): PE's BEGINNER sections skipped, BotE's drawn once a frame in their place
    const DomePack* dome = nullptr;
    bool dome_seen = false, dome_done = false;
    int inject_depth = -1;       // the depth of the dome's sections: their siblings are not followed
    std::vector<uint32_t> dome_list;
    SectionRecord* rec = nullptr;     // Scene::record: sections only, no polygons
    // recording: each viewport's lighting where its first section was met, and
    // how many sections it holds; the commonest viewport's is kept (Scud's first
    // viewport is a see-through layer with a sun of its own, TECHNICAL 15)
    struct RecLight { uint32_t vp; float light[11]; Mat coord; size_t count; };
    std::vector<RecLight> rec_lights;
    bool obj_origin = false;          // recording: this node's origin goes to rec->obj_at
    void draw_dome();
    uint64_t toys_drawn = 0;     // SUPER BEGINNER's toys drawn this frame (by Daytona's car number)
    int toy_car = -1;            // the car whose toy is being walked
    int toy_car_at(const float* t) const;   // Daytona's car (s.toy_cars) at this world place, or -1
    void draw_toy(int car);
    bool toy_parent_ok = false;  // toy_parent: this viewport's world -> view (where its AI cars were)
    Mat toy_parent{};
    void draw_lost_toys();
    void toy_drawn_at(int n, const Mat& own, const Mat& parent);
    bool player_shadow_done = false;   // the player's car has its shadow this walk (the game's or ours)
    // light along the track (TECHNICAL 5d "Light along the track"): with a
    // Scud pack (below the HUD's viewports), Daytona's cars take the probes' light at
    // their place: the sun's light x probe_sun, the ambient x probe_amb
    bool pack_lit = false;
    float probe_sun = 1.0f, probe_amb = 1.0f;
    // the game's own self-lit see-through polygons (tyre smoke, spray: drawn
    // in viewports of their own, near the camera) on a pack's course: the
    // ambient scale of the probe under the camera, so smoke is not white in the dark
    float probe_self = 1.0f;
    const bool baked_light = scene_baked_light;
    const bool flame_light = scene_flame_light;
    // flame light (proof of concept, TECHNICAL 5d "Flame light"): the pack's
    // flames as point lights, put in view space once a viewport (by the first
    // world -> view matrix met: the course's camera or a car's parent)
    bool vp_lights_done = false;
    // baked light on the scenery (lighting 2b, TECHNICAL 5d "Baked light on
    // the scenery"): polygons counted alike when baking and drawing, so each
    // finds its own values. bake_polys: 16 floats a polygon (4 world places,
    // the face normal, vertices); inst_light: the instance's, 4 slots of (sun,
    // sky) bytes a polygon
    std::vector<float>* bake_polys = nullptr;
    const uint8_t* inst_light = nullptr;
    uint32_t inst_polys = 0, poly_n = 0;
    uint32_t vp_light_first = 0, vp_light_count = 0;   // this viewport's lights (set by add_flame_lights)
    Mat last_wv{};                                     // the last list's camera: viewports with the same share it
    uint32_t last_first = 0, last_count = 0;
    bool have_last = false;
    void add_flame_lights(const Mat& world_to_view);
    int vp_index = 0;            // viewports with polygons so far (M3_ONLY_VP)
    bool no_cull = getenv("M3_NO_CULL") != nullptr; // debug: draw back faces too
    bool full_light = getenv("M3_FULL_LIGHT") != nullptr; // debug: every polygon at full light
    const bool tint_all = scene_tint_all;   // read once a walk (scene.h)
    const bool car_shadow = scene_car_shadow;
    const char* skip_tex = getenv("M3_SKIP_TEX");   // debug (read once a walk: getenv is slow on Windows / Wine)

    // node / display list memory: addresses with bit 0x800000 are in the display list RAM
    const uint32_t* mem(uint32_t addr, uint32_t words) const {
        if (addr & 0x800000) {
            uint32_t a = addr & 0x7fffff;
            if (a + words > rp->display_list_ram.size()) return nullptr;
            return &rp->display_list_ram[a];
        }
        if (addr + words > rp->culling_ram.size()) return nullptr;
        return &rp->culling_ram[addr];
    }
    bool load_matrix(uint32_t n, Mat& out) const {
        const uint32_t* p = mem(matrix_base + n * 12, 12);
        if (!p) return false;
        out = Mat{};
        // translation in words 0-2, the 3x3 part column by column in 3-11
        out.m[0][0] = f32(p[3]); out.m[0][1] = f32(p[6]); out.m[0][2] = f32(p[9]);
        out.m[1][0] = f32(p[4]); out.m[1][1] = f32(p[7]); out.m[1][2] = f32(p[10]);
        out.m[2][0] = f32(p[5]); out.m[2][1] = f32(p[8]); out.m[2][2] = f32(p[11]);
        out.m[3][0] = f32(p[0]); out.m[3][1] = f32(p[1]); out.m[3][2] = f32(p[2]);
        out.m[3][3] = 1;
        return true;
    }

    void model(uint32_t addr);
    void model_polys(uint32_t addr, const Mat& mv);
    void block(uint32_t addr);
    void link(uint32_t link);
    void list(uint32_t addr);
    void viewport(int pri, uint32_t addr, int depth);
};

void Walker::link(uint32_t l) {
    if (l == 0 || l == 0x0fffffff || l == 0x00800800 || l == 0x01000000) return;
    switch (l >> 24) {
    case 0x00: block(l & 0xffffff); break;
    case 0x01: case 0x03: model(l & 0xffffff); break;
    case 0x04: list(l & 0xffffff); break;
    default: break;
    }
}

void Walker::list(uint32_t addr) {
    if (list_depth > 2) return;
    const uint32_t* p = mem(addr, 1);
    if (!p) return;
    list_depth++;
    // find the end (bit 0x02000000 marks the last entry), then draw backwards
    int n = 0;
    for (; n < 4096; n++) {
        const uint32_t* e = mem(addr + n, 1);
        if (!e) break;
        uint32_t a = *e;
        if (a & 0x02000000) { n++; break; }
        if (a == 0 || (a >> 24) != 0) break;
    }
    static const bool print_lists = getenv("M3_PRINT_PATH") != nullptr;   // debug: lists' entries
    if (print_lists) { fprintf(stderr, "list %06x:", addr); for (int i = 0; i < n; i++) fprintf(stderr, " %08x", *mem(addr + i, 1)); fprintf(stderr, "\n"); }
    while (n > 0) {
        uint32_t a = *mem(addr + --n, 1) & 0xffffff;
        if (a != 0 && a != 0x800800) block(a);
    }
    list_depth--;
}

void Walker::block(uint32_t addr) {
    // Step 1.0 nodes lack the two words Step 1.5+ have after word 0 (MAME draw_block)
    const int off = rp->step < 0x15 ? 2 : 0;
    const uint32_t* node = mem(addr, 10);
    // nesting and a budget of nodes (a chain of siblings that loops)
    if (!node || node_depth > 48 || sp >= 62 || s.nodes >= 400000) return;
    if ((node[0] & 0x300) == 0x300) { // both bits: the node is not drawn (its sibling still is)
        if ((node[0] & 7) != 6) link(node[8 - off]);
        return;
    }
    s.nodes++;
    node_depth++;
    if (node_depth == 1 && !top_node) top_node = addr;
    if (node_depth < 64) path[node_depth] = addr;
    static const long print_path = getenv("M3_PRINT_PATH") ? strtol(getenv("M3_PRINT_PATH"), nullptr, 16) : -1;   // debug: the node path to static nodes from this one up (to 0x2000 words on)
    if (print_path >= 0 && !(addr & 0x800000) && (!in_static || getenv("M3_PATH_STATIC")) && addr >= uint32_t(print_path) && addr < uint32_t(print_path) + 0x2000) {
        fprintf(stderr, "path %06x vp %u T %.1f %.1f %.1f:", addr, vp_pri, stack[sp].m[3][0], stack[sp].m[3][1], stack[sp].m[3][2]);
        for (int d = 1; d < node_depth && d < 64; d++) fprintf(stderr, " %06x", path[d]);
        fprintf(stderr, "\n");
    }
    static const long print_words = getenv("M3_PRINT_NODE_WORDS") ? strtol(getenv("M3_PRINT_NODE_WORDS"), nullptr, 16) : -1;   // debug: that node's words, and the display list its child points into
    if (addr == uint32_t(print_words)) {
        fprintf(stderr, "node %06x:", addr);
        for (int i = 0; i < 10; i++) fprintf(stderr, " %08x", node[i]);
        const uint32_t ch = node[7 - off] & 0xffffff;
        if (ch & 0x800000)
            if (const uint32_t* l = mem(ch, 16)) { fprintf(stderr, " | list %06x:", ch); for (int i = 0; i < 16; i++) fprintf(stderr, " %08x", l[i]); }
        fprintf(stderr, "\n");
    }
    const bool was_static = in_static;
    if (addr == PE_MAP_NODE && live_vp && rp == own_rp) live_vp->course_map = true;   // (a mirrored race flips it about its own middle)
    if (addr == PE_MAP_NODE && dome && dome->map_node && rp == own_rp && !in_static) {
        // a Scud course's HUD map in place of PE's BEGINNER map: Scud's node
        // walked in its memories under PE's map matrix (both in world
        // coordinates; the graft fits PE's scale and centre to Scud's road)
        node_depth--;
        const int save_inject = inject_depth;
        rp = &dome->mem;
        inject_depth = node_depth + 1;
        block(dome->map_node);
        inject_depth = save_inject;
        rp = own_rp;
        if ((node[0] & 7) != 6) link(node[8 - off]);
        return;
    }
    if ((addr & 0x800000) && node_depth == 2 && dome && rp == own_rp && s.player_car.size() == 6 && !(node[0] & 0x10) && (node[3 - off] & 0xfff)) {
        Mat own;   // a display-list node at the player's car: its viewport is the cars'
        if (load_matrix(node[3 - off] & 0xfff, own) && near_stretch(s.player_car.data(), own.m[3]))
            for (uint32_t& t : car_tops[0]) {
                if (t == top_node) break;
                if (!t) { t = top_node; break; }
            }
    }
    if (!(addr & 0x800000) && !in_static && dome && rp == own_rp) {
        // the dome: PE's BEGINNER course sections (and then its fences) give way to BotE's;
        // not in the cars' viewports, where the Hornet's parts lie in the fence range
        const bool course = addr >= PE_COURSE_LO && addr < PE_COURSE_HI;
        bool fences = addr >= PE_FENCES_LO && addr < PE_FENCES_HI;
        for (int f = 0; f < 2 && fences; f++)
            for (uint32_t t : car_tops[f])
                if (t && t == top_node) fences = false;
        if (course) dome_seen = true;
        if (course || (fences && dome_seen)) {
            node_depth--;
            if (!dome_done) draw_dome();
            if ((node[0] & 7) != 6) link(node[8 - off]);
            return;
        }
    }
    if (!(addr & 0x800000) && !in_static) {
        // debug (stage 9 study): M3_HIDE=LO-HI,..: sections in those culling RAM ranges not drawn
        static const std::vector<std::pair<uint32_t, uint32_t>> hide = [] {
            std::vector<std::pair<uint32_t, uint32_t>> v;
            if (const char* h = getenv("M3_HIDE"))
                for (const char* q = h; *q;) {
                    unsigned lo = 0, hi = 0; int n = 0;
                    if (sscanf(q, "%x-%x%n", &lo, &hi, &n) != 2) break;
                    v.push_back({lo, hi});
                    q += n;
                    if (*q == ',') q++;
                }
            return v;
        }();
        bool hidden = false;
        for (auto& [lo, hi] : hide) hidden |= addr >= lo && addr < hi;
        for (auto& [lo, hi] : s.hide) hidden |= addr >= lo && addr < hi;
        if (hidden && rp == own_rp) {
            node_depth--;
            if ((node[0] & 7) != 6) link(node[8 - off]);
            return;
        }
        in_static = true;
        if (sections_out && rp == own_rp) (*sections_out)[uint64_t(top_node) << 32 | addr]++;
        // (not in priority-3 viewports: drawn over everything, the HUD's level;
        // Scud's sun flare lies in its backdrop's range there, TECHNICAL 15)
        if (rec && vp_pri < 3 && rec->in(addr)) {
            if (rec_lights.empty() || rec_lights.back().vp != vp_addr) {   // the viewport's lighting, its sun still in view space (record() turns it)
                RecLight r{vp_addr, {}, coord, 0};
                float* l = r.light;
                for (int j = 0; j < 3; j++) l[j] = light[j];
                l[3] = light_intensity; l[4] = ambient;
                for (int j = 0; j < 3; j++) l[5 + j] = cur_vp.fog[j];
                l[8] = cur_vp.fog_density; l[9] = cur_vp.fog_start; l[10] = cur_vp.fog_ambient;
                rec_lights.push_back(r);
            }
            rec_lights.back().count++;
            rec->nodes.push_back(addr);
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) rec->rel.push_back(stack[sp].m[r][c]);   // the parent's matrix; made relative in record()
        } else if (rec && rec->objects && vp_pri < 3) {
            // a model placed outside the ranges (Scud's yachts, palms, planes,
            // pins: boot-loaded models under per-frame nodes; TECHNICAL 15);
            // its own origin taken below, once the node's matrix is applied
            rec->obj_nodes.push_back(addr);
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) rec->obj_rel.push_back(stack[sp].m[r][c]);
            obj_origin = true;
        }
    }
    if (dump_polys > 0)
        fprintf(stderr, "node @%06x depth %d: %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x\n", addr, node_depth,
                node[0], node[1], node[2], node[3], node[4], node[5], node[6], node[7], node[8], node[9]);
    const uint32_t save_ox = tex_off_x, save_oy = tex_off_y, save_op = tex_off_page;
    if (off == 0 && (node[2] & 0x8000)) {
        tex_off_x = (node[2] >> 7) & 0x3f;
        tex_off_y = node[2] & 0x1f;
        tex_off_page = (node[2] >> 14) & 1;
    }
    uint32_t child = node[7 - off];
    uint32_t mat_index = node[3 - off] & 0xfff;
    sp++;
    stack[sp] = stack[sp - 1];
    if (node[0] & 0x10) {
        Mat t = identity();
        t.m[3][0] = f32(node[4 - off]); t.m[3][1] = f32(node[5 - off]); t.m[3][2] = f32(node[6 - off]);
        stack[sp] = mul(t, stack[sp]);
    } else if (mat_index != 0) {
        static const bool print_mats = getenv("M3_PRINT_MATS") != nullptr;   // debug: nodes taking a matrix from the table
        if (print_mats) fprintf(stderr, "mat %u node %06x static %d graft %d\n", mat_index, addr, int(in_static), int(rp != own_rp));
        Mat m;
        if (load_matrix(mat_index, m)) stack[sp] = mul(m, stack[sp]);
    }
    if (node[0] & 0x80) {
        // reset: the rotation goes back to the viewport's coordinate system,
        // position and scale kept (camera-facing objects: Daytona 2's hint
        // panels). Understood from Supermodel's New3D; MAME lacks it.
        Mat& m = stack[sp];
        for (int i = 0; i < 3; i++) {
            float len = std::sqrt(m.m[i][0] * m.m[i][0] + m.m[i][1] * m.m[i][1] + m.m[i][2] * m.m[i][2]);
            for (int j = 0; j < 3; j++) m.m[i][j] = i == j ? len : 0.0f;
        }
    }
    if (print_path >= 0 && (addr & 0x800000) && node_depth >= 2) {   // debug: the node's own matrix (a car's?)
        float cam[3]; camera_pos(stack[sp - 1], cam);
        Mat own = identity(); if (mat_index) load_matrix(mat_index, own);
        fprintf(stderr, "dl%d %06x mat %u flags %08x child %08x own T %.1f %.1f %.1f cam %.1f %.1f %.1f\n", node_depth, addr, mat_index, node[0], child, own.m[3][0], own.m[3][1], own.m[3][2], cam[0], cam[1], cam[2]);
    }
    if (obj_origin) {   // (recording) the object's origin, view space; to world in record()
        for (int c = 0; c < 3; c++) rec->obj_at.push_back(stack[sp].m[3][c]);
        obj_origin = false;
    }
    // the player's car shadow (TECHNICAL 5d "The player's car shadow"): the
    // AI cars' shadow nodes teach the game's shadow node and flatness; the
    // player's car body (a rigid node at car 0's place) gets the same, drawn
    // after it at its matrix with the y row flattened
    bool player_shadow = false;
    Mat shadow_own{};
    static const bool print_shadow = getenv("M3_PRINT_SHADOW") != nullptr;   // debug: the shadows and rigid car bodies met
    if (car_shadow && (addr & 0x800000) && node_depth == 2 && rp == own_rp && !rec && !(node[0] & 0x10) && mat_index) {
        Mat own;
        if (load_matrix(mat_index, own)) {
            auto dot = [&](int a, int b) { return own.m[a][0] * own.m[b][0] + own.m[a][1] * own.m[b][1] + own.m[a][2] * own.m[b][2]; };
            const float l0 = dot(0, 0), l1 = dot(1, 1), l2 = dot(2, 2);
            const bool sides = l0 > 0.8f && l0 < 1.25f && std::fabs(l2 / l0 - 1.0f) < 0.05f && std::fabs(dot(0, 2)) / l0 < 0.05f;
            const bool mine = s.player_car.size() == 6 && near_stretch(s.player_car.data(), own.m[3]);
            if (sides && l1 > 0.0025f * l0 && l1 < 0.04f * l0 && child && !(child >> 24)) {   // an arcade shadow (flattened to about a tenth)
                shadow_child = child;
                shadow_flat = std::sqrt(l1 / l0);
                shadow_vrom = rp->vrom;
                if (mine) player_shadow_done = true;
                if (print_shadow) fprintf(stderr, "shadow dl %06x mat %u child %06x flat %.3f at %.1f %.1f %.1f%s\n", addr, mat_index, child, shadow_flat, own.m[3][0], own.m[3][1], own.m[3][2], mine ? " (the player's)" : "");
            } else if (sides && std::fabs(l1 / l0 - 1.0f) < 0.05f && print_shadow) {
                fprintf(stderr, "body dl %06x mat %u child %06x at %.1f %.1f %.1f%s\n", addr, mat_index, child, own.m[3][0], own.m[3][1], own.m[3][2], mine ? " (the player's)" : "");
            }
            if (sides && mine && std::fabs(l1 / l0 - 1.0f) < 0.05f && !player_shadow_done && shadow_child && shadow_vrom == rp->vrom) {
                player_shadow = true;
                shadow_own = own;
            }
        }
    }
    const float save_psun = probe_sun, save_pamb = probe_amb;
    if (pack_lit && rp == own_rp && !rec && (addr & 0x800000) && node_depth == 2) {
        // a car (its own matrix at its world place): the light of the probes there
        Mat own = identity();
        bool placed = false;
        if (node[0] & 0x10) { own.m[3][0] = f32(node[4 - off]); own.m[3][1] = f32(node[5 - off]); own.m[3][2] = f32(node[6 - off]); placed = true; }
        else if (mat_index) placed = load_matrix(mat_index, own);
        if (placed && !vp_lights_done) add_flame_lights(mul(stack[sp - 1], coord));
        float sun, sky;
        if (placed && dome->probe_at(own.m[3], sun, sky)) {
            probe_scales(sun, sky, probe_sun, probe_amb);
            static const bool print = getenv("M3_PRINT_PROBE") != nullptr;   // debug: each car's light
            if (print) fprintf(stderr, "probe dl %06x at %.1f %.1f %.1f: sun %.2f sky %.2f -> x%.2f x%.2f\n", addr, own.m[3][0], own.m[3][1], own.m[3][2], sun, sky, probe_sun, probe_amb);
        } else if (placed && getenv("M3_PRINT_PROBE")) {
            float best = 1e30f; const float* bq = nullptr;
            for (size_t k = 0; k * DomePack::PROBE < dome->probes.size(); k++) {
                const float* q = &dome->probes[k * DomePack::PROBE];
                if (q[4] < 0) continue;
                const float d = (q[0] - own.m[3][0]) * (q[0] - own.m[3][0]) + (q[1] - own.m[3][1]) * (q[1] - own.m[3][1]) + (q[2] - own.m[3][2]) * (q[2] - own.m[3][2]);
                if (d < best) { best = d; bq = q; }
            }
            if (bq) fprintf(stderr, "probe miss dl %06x at %.1f %.1f %.1f: nearest %.1f %.1f %.1f (%.1f away)\n", addr, own.m[3][0], own.m[3][1], own.m[3][2], bq[0], bq[1], bq[2], std::sqrt(best));
        }
    }
    static const bool print_near_any = getenv("M3_PRINT_TOY_NEAR") != nullptr;
    if (!s.toy_cars.empty() && dome && rp == own_rp && !rec && (addr & 0x800000) && (node_depth == 2 || print_near_any) && !dome->toy_first.empty()) {
        // SUPER BEGINNER's toys (TECHNICAL 15): a node of one of Daytona's AI
        // cars (its own matrix puts it at the car's place: body, shadow,
        // wheels) is not drawn; the car's toy is drawn once at the first
        Mat own = identity();
        bool placed = false, moved_only = false;
        if (node[0] & 0x10) { own.m[3][0] = f32(node[4 - off]); own.m[3][1] = f32(node[5 - off]); own.m[3][2] = f32(node[6 - off]); placed = moved_only = true; }
        else if (mat_index) placed = load_matrix(mat_index, own);
        const int n = placed ? toy_car_at(own.m[3]) : -1;
        static const bool print_near = getenv("M3_PRINT_TOY_NEAR") != nullptr;   // debug: display-list nodes within 4 units of the player's car
        if (print_near && placed && s.toy_cars.size() >= 6) {
            const float dx = own.m[3][0] - s.toy_cars[0], dy = own.m[3][1] - s.toy_cars[1], dz = own.m[3][2] - s.toy_cars[2];
            if (dx * dx + dy * dy + dz * dz < 16) fprintf(stderr, "near player: dl %06x depth %d at %+.2f %+.2f %+.2f car %d z %+.2f %+.2f %+.2f\n", addr, node_depth, dx, dy, dz, n, own.m[2][0], own.m[2][1], own.m[2][2]);   // z: the node's forward axis
        }
        if (node_depth != 2) goto not_toy;
        // the player's wheels are nodes of their own ~1.56 from its place: left
        // out with it when it is a toy (an AI car's nodes are at its own place)
        bool player_wheel = false;
        if (n < 0 && placed && s.player_toy >= 0 && s.toy_cars.size() >= 6) {
            const float dx = own.m[3][0] - s.toy_cars[0], dy = own.m[3][1] - s.toy_cars[1], dz = own.m[3][2] - s.toy_cars[2];
            player_wheel = dx * dx + dz * dz < 1.8f * 1.8f && std::fabs(dy) < 1.5f;
        }
        if (n > 0 || (n == 0 && s.player_toy >= 0) || player_wheel) {
            // drawn at the body's matrix (rows of one length, square to each
            // other), not the shadow's (flattened on the road)
            auto dot = [&](int a, int b) { return own.m[a][0] * own.m[b][0] + own.m[a][1] * own.m[b][1] + own.m[a][2] * own.m[b][2]; };
            const float l = dot(0, 0);
            bool rigid = l > 1e-6f;
            for (int a = 0; a < 3 && rigid; a++) {
                rigid = std::fabs(dot(a, a) / l - 1.0f) < 0.05f;
                for (int b = a + 1; b < 3 && rigid; b++) rigid = std::fabs(dot(a, b)) / l < 0.05f;
            }
            // the toy goes only on the body's own node: at the car's place (x,
            // z) now or a picture ago, 0.16 above it plus the lift of a crash
            // clip (bowling::car_lifts). Others there are hidden but carry no
            // toy: smoke puffs (rigid, turned, up to ~3 above, 0.04-0.6 aside)
            // listed before the body made it jump and turn for a picture (TECHNICAL
            // 15 "The toys turning and jumping"); the player's 0x800dac / 0x800eba
            // ("SB's special drawn twice"). A car with no body this picture keeps
            // its toy from the last (draw_lost_toys).
            if (rigid && n >= 0 && n < 64 && !(toys_drawn >> n & 1)) {
                bool body = false;
                for (int e = 0; e < 2 && !body; e++) {
                    const float* p = &s.toy_cars[size_t(n) * 6 + size_t(e) * 3];
                    const float lift = s.toy_lifts.size() > size_t(n) * 2 + 1 ? s.toy_lifts[size_t(n) * 2 + size_t(e)] : 0.0f;
                    const float ex = own.m[3][0] - p[0], ez = own.m[3][2] - p[2], up = own.m[3][1] - p[1] - TOY_BODY_UP - lift;
                    const float aside = n == 0 ? TOY_BODY_ASIDE_0 : TOY_BODY_ASIDE;
                    body = ex * ex + ez * ez < aside * aside && std::fabs(up) < TOY_BODY_NEAR;
                }
                static const bool print_body = getenv("M3_PRINT_TOY_BODY") != nullptr;   // debug: each rigid node at a toy's car: taken as its body or not
                if (print_body) {
                    const float* p = &s.toy_cars[size_t(n) * 6];
                    const float lift = s.toy_lifts.size() > size_t(n) * 2 ? s.toy_lifts[size_t(n) * 2] : 0.0f;
                    fprintf(stderr, "toy body f%llu: car %d dl %06x %s aside %.3f up %.2f lift %.2f node %.3f %.3f now %.3f %.3f last %.3f %.3f\n", (unsigned long long)s.board_frame, n, addr, body ? "body" : "not ",
                            std::sqrt((own.m[3][0] - p[0]) * (own.m[3][0] - p[0]) + (own.m[3][2] - p[2]) * (own.m[3][2] - p[2])), own.m[3][1] - p[1] - TOY_BODY_UP, lift, own.m[3][0], own.m[3][2], p[0], p[2], p[3], p[5]);
                }
                if (body && !moved_only) {
                    toys_drawn |= 1ull << n;
                    draw_toy(n);
                    toy_drawn_at(n, own, stack[sp - 1]);
                }
            }
            sp--;
            tex_off_x = save_ox; tex_off_y = save_oy; tex_off_page = save_op;
            in_static = was_static;
            probe_sun = save_psun; probe_amb = save_pamb;
            const bool sibling = (node[0] & 7) != 6 && node_depth != inject_depth;
            node_depth--;
            if (sibling) link(node[8 - off]);
            return;
        }
    }
not_toy:
    const uint32_t save_node = node_addr;
    node_addr = addr;
    const int models_before = s.models;
    const size_t verts_before = s.opaque.size() + s.alpha.size();
    if (rec && in_static) {
        // recording: below a section nothing more is needed
    } else if (node[0] & 0x08) { // pointer list (LOD): the first entry
        // The table holds models when the child pointer has bit 24, else
        // culling nodes (Scud's MEDIUM: the stone head in the START arch,
        // TECHNICAL 15 "MEDIUM's face"); of nodes, the first entry with
        // bit 24 (the nearest level in use), else the last.
        const uint32_t* l = mem(child & 0xffffff, 4);
        static const bool print_lod = getenv("M3_PRINT_LOD") != nullptr;   // debug: each LOD table met
        if (print_lod && l) fprintf(stderr, "lod node %06x child %08x entries %08x %08x %08x %08x\n", addr, child, l[0], l[1], l[2], l[3]);
        if (l && (child & 0x1000000)) model(l[0] & 0xffffff);
        else if (l) {
            int e = 0;
            while (e < 3 && !(l[e] & 0x1000000)) e++;
            if (l[e] & 0xffffff) block(l[e] & 0xffffff);
        }
    } else link(child);
    node_addr = save_node;
    static const int print_tree = getenv("M3_PRINT_TREE") ? atoi(getenv("M3_PRINT_TREE")) : 0;   // debug: nodes holding at least N models
    if (print_tree > 0 && s.models - models_before >= uint32_t(print_tree))
        fprintf(stderr, "tree vp %u depth %d node %06x models %d flags %08x child %08x next %08x pos %.1f %.1f %.1f\n",
                uint32_t(s.viewports.size()), node_depth, addr, s.models - models_before, node[0], child, node[8 - off],
                stack[sp].m[3][0], stack[sp].m[3][1], stack[sp].m[3][2]);
    // a car body: hundreds of polygons (~2000 in PE's chase view); the tyre
    // smoke's puffs are rigid nodes at the car's place too, 6 vertices each
    // (bug 13: the shadow drawn at a puff's camera-facing matrix, a dark square)
    if (player_shadow && s.opaque.size() + s.alpha.size() - verts_before >= 600) {
        // the player's: as the game draws an AI car's (its node at the car's
        // matrix, the y row a tenth long), under this node's parent
        player_shadow_done = true;
        for (int j = 0; j < 3; j++) shadow_own.m[1][j] *= shadow_flat;
        stack[sp] = mul(shadow_own, stack[sp - 1]);
        tex_off_x = save_ox; tex_off_y = save_oy; tex_off_page = save_op;
        in_static = was_static;
        const uint32_t save = node_addr;
        node_addr = addr;
        link(shadow_child);
        node_addr = save;
    }
    sp--;
    tex_off_x = save_ox; tex_off_y = save_oy; tex_off_page = save_op;
    in_static = was_static;
    probe_sun = save_psun; probe_amb = save_pamb;
    // the sibling is at this node's depth (a long chain of siblings is not
    // nesting: counted as such, BotE's course chains passed the limit and
    // its water was cut, TECHNICAL 12)
    const bool sibling = (node[0] & 7) != 6 && node_depth != inject_depth;
    node_depth--;
    if (sibling) link(node[8 - off]);
}

// the dome's sections for this camera, walked in BotE's memories in place of
// PE's course (once a frame; the textures of what they draw on pages 2-3)
void Walker::draw_dome() {
    dome_done = true;
    float cam[3];
    camera_pos(stack[sp], cam);
    dome->choose(cam, dome_list);
    dome->board_now(dome_list, s.board_done, s.board_laps, s.board_frame);
    if (!dome->sky_art.empty() && s.sky_x < 0) {
        // SUPER BEGINNER's sky layer (TECHNICAL 15 "SB's sky through the
        // windows"): Scud scrolls it 1536 pixels a turn of the camera's
        // heading (the 512-pixel strip three times round), x = -heading
        const float yaw = std::atan2(stack[sp].m[0][2], stack[sp].m[0][0]);
        s.sky_x = int(std::lround(-yaw * (1536.0f / 6.2831853f))) & 511;
        static const bool print = getenv("M3_PRINT_DOME") != nullptr;
        if (print) fprintf(stderr, "dome sky: heading %.1f, x %d\n", yaw * 57.29578f, s.sky_x);
    }
    if (const float* l = dome->light_here()) {
        // the recorded game's lighting where it was here (a Scud course: its
        // sun, ambient and fog by place) for the rest of this viewport
        static const bool print = getenv("M3_PRINT_DOME") != nullptr;
        if (print) fprintf(stderr, "dome light: sample %lld sun %.3f %.3f %.3f int %.3f amb %.3f fog %.3f %.3f %.3f d %.5f s %.3f a %.3f\n",
                           (long long)dome->nearest, l[0], l[1], l[2], l[3], l[4], l[5], l[6], l[7], l[8], l[9], l[10]);
        Mat cv = mul(stack[sp], coord);
        sun_to(l, cv, light);
        light_intensity = l[3]; ambient = l[4];
        if (live_vp) {
            for (int j = 0; j < 3; j++) { live_vp->sun[j] = light[j]; live_vp->fog[j] = l[5 + j]; }
            live_vp->sun_intensity = l[3]; live_vp->ambient = l[4];
            live_vp->fog_density = l[8]; live_vp->fog_start = l[9]; live_vp->fog_ambient = l[10];
        }
    }
    const Real3D* own = rp;
    const int save_inject = inject_depth;
    rp = &dome->mem;
    inject_depth = node_depth + 1;
    // debug (the hall comparison, TECHNICAL 5d): the scenery too lit by the
    const float save_ps = probe_sun, save_pa = probe_amb;
    if (pack_lit && !vp_lights_done) add_flame_lights(mul(stack[sp], coord));
    if (sp < 60) {
        sp++;
        for (uint32_t i : dome_list) {
            if (s.objects_hide && i >= dome->course_sections && dome->sections[i] == s.objects_hide) continue;   // ours instead (s.objects)
            // the section where BotE drew it: its matrix relative to the camera, then the camera
            Mat rel = identity();
            const float* m = &dome->mats[size_t(i) * 12];
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) rel.m[r][c] = m[r * 3 + c];
            stack[sp] = mul(rel, stack[sp - 1]);
            const bool vl = baked_light && dome->vlight_first.size() == dome->sections.size() + 1;
            inst_light = vl && dome->vlight_first[i + 1] > dome->vlight_first[i] ? &dome->vlight[size_t(dome->vlight_first[i]) * 8] : nullptr;
            inst_polys = vl ? dome->vlight_first[i + 1] - dome->vlight_first[i] : 0;
            poly_n = 0;
            // MEDIUM's stone head stands under the hall's roof: the bake took its light to a third,
            // where Scud lights it fully (TECHNICAL 5d "The head left out of the baked light")
            if (dome->sections[i] == SCUD_MEDIUM_HEAD) inst_light = nullptr;
            block(dome->sections[i]);
        }
        inst_light = nullptr;
        for (const auto& o : s.objects) {   // ours (world matrices, as the pack's)
            Mat rel = identity();
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) rel.m[r][c] = o.m[r * 3 + c];
            stack[sp] = mul(rel, stack[sp - 1]);
            block(o.node);
        }
        sp--;
    }
    probe_sun = save_ps; probe_amb = save_pa;
    inject_depth = save_inject;
    rp = own;
    s.dome_drawn = true;
}

void Walker::add_flame_lights(const Mat& wv) {
    vp_lights_done = true;
    if (!flame_light || !dome || dome->flames.empty()) return;
    if (have_last && !memcmp(&last_wv, &wv, sizeof wv)) { vp_light_first = last_first; vp_light_count = last_count; return; }
    vp_light_first = uint32_t(s.point_lights.size() / 8);
    static const float radius = getenv("M3_FLAME_R") ? float(atof(getenv("M3_FLAME_R"))) : 40.0f;
    static const float power = getenv("M3_FLAME_I") ? float(atof(getenv("M3_FLAME_I"))) : 2.5f;
    // the nearest to the eye first, at most 32 (the shader's list), within 150
    struct L { float d, p[3]; uint32_t i; };
    std::vector<L> near;
    for (size_t i = 0; i * 3 < dome->flames.size(); i++) {
        const float* f = &dome->flames[i * 3];
        L l{};
        for (int j = 0; j < 3; j++) l.p[j] = f[0] * wv.m[0][j] + f[1] * wv.m[1][j] + f[2] * wv.m[2][j] + wv.m[3][j];
        l.d = l.p[0] * l.p[0] + l.p[1] * l.p[1] + l.p[2] * l.p[2];
        l.i = uint32_t(i);
        if (l.d < 150.0f * 150.0f) near.push_back(l);
    }
    std::sort(near.begin(), near.end(), [](const L& a, const L& b) { return a.d < b.d; });
    static const size_t most = getenv("M3_FLAME_MAX") ? size_t(atoi(getenv("M3_FLAME_MAX"))) : 8;   // cost: each pixel looks at every light (HD 620: ~1 ms a light at 1080p)
    if (near.size() > most) near.resize(most);
    if (getenv("M3_PRINT_FLAMES")) {   // debug: the lights put in this viewport
        fprintf(stderr, "flame lights vp %06x pri %u: %zu", vp_addr, vp_pri, near.size());
        for (size_t k = 0; k < near.size() && k < 4; k++) fprintf(stderr, " (%.1f %.1f %.1f)", near[k].p[0], near[k].p[1], near[k].p[2]);
        fprintf(stderr, "\n");
    }
    const float t = float(toy_build);   // pictures built: the flicker's clock
    for (const L& l : near) {
        // a flame's flicker: two slow waves and a fast one, each flame its own
        const float k = 0.82f + 0.10f * std::sin(t * 0.31f + l.i * 1.7f) + 0.05f * std::sin(t * 0.83f + l.i * 3.1f) + 0.03f * std::sin(t * 2.3f + l.i * 0.7f);
        const float c[3] = {1.0f * power * k, 0.55f * power * k, 0.22f * power * k};
        s.point_lights.insert(s.point_lights.end(), {l.p[0], l.p[1], l.p[2], radius, c[0], c[1], c[2], 0.0f});
    }
    vp_light_count = uint32_t(s.point_lights.size() / 8) - vp_light_first;
    last_wv = wv; last_first = vp_light_first; last_count = vp_light_count; have_last = true;
}

int Walker::toy_car_at(const float* t) const {
    const size_t n = s.toy_cars.size() / 6;
    for (size_t i = 0; i < n; i++)
        if (near_stretch(&s.toy_cars[i * 6], t)) return int(i);
    return -1;
}

// The game leaves a car out of its picture for a frame or a few when the
// car's middle is at the edge of the view or just behind the eye; its own
// stock car would not be seen, but a longer toy (the bus) reaches into the
// picture and blinked. Such a car keeps its toy, at its place now with the
// rotation it last had (TECHNICAL 15 "Toys kept").
void Walker::draw_lost_toys() {
    if (!toy_parent_ok || sp + 2 >= 60) return;
    float eye[3];
    camera_pos(toy_parent, eye);
    const size_t n = std::min<size_t>(64, s.toy_cars.size() / 6);
    const int save_depth = node_depth;
    for (size_t c = 1; c < n; c++) {
        const ToyMemo& tm = toy_memo[c];
        if (!tm.ok || (toys_drawn >> c & 1) || tm.build == toy_build || toy_build - tm.build > TOY_KEEP) continue;
        const float* p = &s.toy_cars[c * 6];
        const float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2];
        if (dx * dx + dy * dy + dz * dz > TOY_KEEP_NEAR * TOY_KEEP_NEAR) continue;
        Mat w = identity();
        for (int r = 0; r < 4; r++)
            for (int k = 0; k < 3; k++) w.m[r][k] = tm.m[r * 3 + k] + (r == 3 ? p[k] : 0.0f);
        static const bool print = getenv("M3_PRINT_TOYS") != nullptr;
        if (print) fprintf(stderr, "toy kept: car %zu, %u pictures\n", c, toy_build - tm.build);
        toys_drawn |= 1ull << c;
        node_depth = 2;
        sp++;
        stack[sp] = mul(w, toy_parent);
        draw_toy(int(c));
        sp--;
    }
    node_depth = save_depth;
}

void Walker::toy_drawn_at(int n, const Mat& own, const Mat& parent) {
    static const bool print = getenv("M3_PRINT_TOY_YAW") != nullptr;   // debug: each toy's yaw and place where drawn
    if (print) fprintf(stderr, "toy yaw %u: car %d yaw %.1f at %.2f %.2f %.2f\n", toy_build, n, std::atan2(own.m[2][0], own.m[2][2]) * 57.3f, own.m[3][0], own.m[3][1], own.m[3][2]);
    ToyMemo& tm = toy_memo[n];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++) tm.m[r * 3 + c] = own.m[r][c] - (r == 3 ? s.toy_cars[size_t(n) * 6 + c] : 0.0f);
    tm.build = toy_build; tm.ok = true;
    toy_parent = parent; toy_parent_ok = true;
}

// a toy at the car's matrix (stack[sp]): the recorded car's parts (TECHNICAL 15)
void Walker::draw_toy(int car) {
    const DomePack& d = *dome;
    const uint32_t* first = d.toy_first.data();
    if (d.toy_first.size() != 257 || d.toy_kinds.empty()) return;
    // the recorded game's car of the same number: its kind's parts; a kind
    // never recorded: another in turn
    size_t c = car == 0 && s.player_toy >= 0 ? size_t(s.player_toy) & 255 : d.toy_kinds[size_t(car) % d.toy_kinds.size()];
    if (first[c] == first[c + 1]) {
        size_t have = 0;
        for (size_t i = 0; i < DomePack::TOY_FLAME; i++) have += first[i] != first[i + 1];   // (not the flame, the shell)
        if (!have) return;
        size_t want = size_t(car) % have;
        for (c = 0; c < DomePack::TOY_FLAME; c++) if (first[c] != first[c + 1] && want-- == 0) break;
    }
    static const bool print = getenv("M3_PRINT_TOYS") != nullptr;   // debug: each toy drawn
    if (print) fprintf(stderr, "toy: car %d as kind %zx (%u parts) at %.1f %.1f %.1f (view)\n", car, c, first[c + 1] - first[c],
                       stack[sp].m[3][0], stack[sp].m[3][1], stack[sp].m[3][2]);
    if (sp >= 60) return;
    const Real3D* own = rp;
    const int save_inject = inject_depth;
    rp = &d.mem;
    inject_depth = node_depth + 1;
    sp++;
    toy_car = car;
    if (car == 0) {   // where Daytona's camera has it (the shift taken off)
        const Mat v = mul(stack[sp - 1], coord);
        for (int j = 0; j < 3; j++) player_toy_at[j] = v.m[3][j] - coord.m[3][j];
        static const bool print_at = getenv("M3_PRINT_PLAYER_TOY") != nullptr;   // debug: where the player's toy is, the camera's shift
        const float* e = dome->toy_cam.size() == 256 * 3 ? &dome->toy_cam[size_t(s.player_toy & 255) * 3] : nullptr;
        if (print_at) fprintf(stderr, "player toy %u (frame %llu): at %.2f %.2f %.2f, shift %.2f %.2f, Scud's camera %.2f %.2f %.2f\n", toy_build, (unsigned long long)s.board_frame, player_toy_at[0], player_toy_at[1], player_toy_at[2], coord.m[3][1], coord.m[3][2],
                              e ? e[0] : 0.f, e ? e[1] : 0.f, e ? e[2] : 0.f);
        player_toy_build = toy_build;
    }
    const size_t o0 = s.opaque.size();
    uint32_t from = first[c], to = first[c + 1];
    if (c < d.toy_cycle.size() && d.toy_cycle[c] && to > from) {
        // poses in turn (SB's cat special): by the player's distance travelled,
        // as Scud's cat runs (24 poses, 2 a frame at ~260 km/h: one each 0.6 units)
        static float travelled = 0;
        static uint32_t counted = ~0u;
        if (counted != toy_build && s.player_car.size() >= 6) {
            const float* p = s.player_car.data();
            const float dx = p[0] - p[3], dz = p[2] - p[5], step = std::sqrt(dx * dx + dz * dz);
            if (step < 10) travelled = std::fmod(travelled + step, 1e4f);
            counted = toy_build;
        }
        from += uint32_t(travelled / 0.6f) % (to - from);
        to = from + 1;
    }
    // the in-car views (the car's place within 3 of the eye): the player's toy
    // not drawn (Daytona's car is left out all the same): the eye would be inside it
    if (car == 0) {
        const float* q = player_toy_at;
        if (!player_toy_pushed && q[0] * q[0] + q[1] * q[1] + q[2] * q[2] < 9.0f) from = to;
    }
    // the rocket boosting: one of its flame's frames, a new one each picture
    // (Scud's: frame & 7, in node order backwards), in the rocket's axes
    uint32_t flame = ~0u;
    const size_t fk = DomePack::TOY_FLAME;
    if (car == 0 && s.player_boost && c == DomePack::TOY_ROCKET && from < to && first[fk + 1] > first[fk])
        flame = first[fk] + (first[fk + 1] - first[fk] - 1 - toy_build % (first[fk + 1] - first[fk]));
    for (uint32_t i = from; i < to + (flame != ~0u); i++) {
        const uint32_t k = i < to ? i : flame;
        Mat rel = identity();
        const float* m = &d.toy_mats[size_t(k) * 12];
        for (int r = 0; r < 4; r++)
            for (int j = 0; j < 3; j++) rel.m[r][j] = m[r * 3 + j];
        stack[sp] = mul(rel, stack[sp - 1]);
        static const bool print_words = getenv("M3_PRINT_TOY_WORDS") != nullptr;   // debug: each part's node words
        if (print_words) {
            const uint32_t* w = mem(d.toy_nodes[k], 10);
            fprintf(stderr, "toy part %x:", d.toy_nodes[k]);
            for (int i = 0; w && i < 10; i++) fprintf(stderr, " %08x", w[i]);
            fprintf(stderr, "\n");
        }
        block(d.toy_nodes[k]);
    }
    toy_car = -1;
    static const bool print_size = getenv("M3_PRINT_TOY_SIZE") != nullptr;   // debug: each kind's extents in the car's axes (once)
    static uint32_t sized[8];
    if (print_size && c < 256 && !(sized[c / 32] >> (c % 32) & 1) && s.opaque.size() > o0) {
        sized[c / 32] |= 1u << (c % 32);
        const Mat& m = stack[sp - 1];
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t i = o0; i < s.opaque.size(); i++) {
            float d[3];
            for (int j = 0; j < 3; j++) d[j] = s.opaque[i].pos[j] / (coord.m[j][j] != 0 ? coord.m[j][j] : 1.0f) - m.m[3][j];
            for (int a = 0; a < 3; a++) {
                const float l2 = m.m[a][0] * m.m[a][0] + m.m[a][1] * m.m[a][1] + m.m[a][2] * m.m[a][2];
                const float v = (d[0] * m.m[a][0] + d[1] * m.m[a][1] + d[2] * m.m[a][2]) / l2;
                lo[a] = std::min(lo[a], v); hi[a] = std::max(hi[a], v);
            }
        }
        fprintf(stderr, "toy size: kind %zx x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f\n", c, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
    }
    sp--;
    inject_depth = save_inject;
    rp = own;
}

void Walker::model(uint32_t addr) {
    if (rec) return;
    const Mat mv = mul(stack[sp], coord);
    SceneInstance in{};
    in.first_opaque = uint32_t(s.opaque.size());
    in.first_alpha = uint32_t(s.alpha.size());
    model_polys(addr, mv);
    in.opaque_count = uint32_t(s.opaque.size()) - in.first_opaque;
    in.alpha_count = uint32_t(s.alpha.size()) - in.first_alpha;
    if (!in.opaque_count && !in.alpha_count) return;
    uint64_t k = (uint64_t(node_addr & 0xffffff) << 32) | (addr & 0xffffffffu);
    k ^= (uint64_t(vp_addr) * 4 + vp_pri) * 0x9E3779B97F4A7C15ull;
    if (rp != own_rp) k ^= 0xD0E0000000000000ull;   // the dome's models: other memories
    if (toy_car >= 0) k ^= uint64_t(toy_car + 1) * 0x2545F4914F6CDD1Dull;   // a toy: its car's own (smoothing matches each car to itself)
    in.key = k;
    static const bool print_models = getenv("M3_PRINT_MODELS") != nullptr;   // debug: with its node and place (view space)
    if (print_models) fprintf(stderr, "  drawn %07x node %06x%s vp %d rows %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f T %.1f %.1f %.1f, %u+%u vertices\n", addr, node_addr, rp != own_rp ? " pack" : "", vp_pri, mv.m[0][0], mv.m[0][1], mv.m[0][2], mv.m[1][0], mv.m[1][1], mv.m[1][2], mv.m[2][0], mv.m[2][1], mv.m[2][2],
                              mv.m[3][0], mv.m[3][1], mv.m[3][2], in.opaque_count, in.alpha_count);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 3; j++) in.m[i][j] = mv.m[i][j];
    in.viewport = uint32_t(s.viewports.size());
    s.instances.push_back(in);
}

void Walker::model_polys(uint32_t addr, const Mat& mv) {
    // polygon RAM below word 0x100000, VROM above
    const uint32_t* base;
    uint32_t limit;
    if (addr < 0x100000) { base = rp->polygon_ram.data() + addr; limit = uint32_t(rp->polygon_ram.size()) - addr; }
    else { if (addr >= rp->vrom_words) return; base = rp->vrom + addr; limit = rp->vrom_words - addr; }
    s.models++;
    static const bool print_models = getenv("M3_PRINT_MODELS") != nullptr;   // debug: every model drawn, its word address
    if (print_models) fprintf(stderr, "model %07x\n", addr);
    struct V { float x, y, z, u, v, nx, ny, nz; uint8_t xb; } prev[4] = {}, cur[4];
    uint32_t i = 0;
    bool first = true;
    // positions: 17.7 fixed point on Step 1.0, 13.11 from Step 1.5 (MAME render_one)
    const float fixed = rp->step < 0x15 ? 1.0f / 128.0f : 1.0f / 2048.0f;
    for (int guard = 0; guard < 100000; guard++) {
        if (i + 7 > limit) return;
        const uint32_t* h = base + i;
        i += 7;
        if (first && (h[0] & 0x0f)) return;
        first = false;
        if (h[6] == 0) return;
        bool last = h[1] & 4;
        int nv = (h[0] & 0x40) ? 4 : 3;
        float uvscale = (h[1] & 0x40) ? 1.0f : 1.0f / 8.0f;
        int k = 0;
        for (int v = 0; v < 4; v++) if (h[0] & (1 << v)) cur[k++] = prev[v];
        for (; k < nv; k++) {
            if (i + 4 > limit) return;
            uint32_t xw = base[i], yw = base[i + 1], zw = base[i + 2], uvw = base[i + 3];
            i += 4;
            cur[k].x = float(int32_t(xw) >> 8) * fixed;
            cur[k].y = float(int32_t(yw) >> 8) * fixed;
            cur[k].z = float(int32_t(zw) >> 8) * fixed;
            cur[k].u = float(uint16_t(uvw >> 16));
            cur[k].v = float(uint16_t(uvw));
            cur[k].nx = float(int8_t(xw)) / 127.0f;
            cur[k].ny = float(int8_t(yw)) / 127.0f;
            cur[k].nz = float(int8_t(zw)) / 127.0f;
            cur[k].xb = uint8_t(xw);       // fixed shading: the light value
        }
        memcpy(prev, cur, sizeof prev);
        const uint32_t pidx = poly_n++;
        if (bake_polys) {
            for (int v = 0; v < 4; v++)
                for (int j = 0; j < 3; j++)
                    bake_polys->push_back(v < nv ? cur[v].x * mv.m[0][j] + cur[v].y * mv.m[1][j] + cur[v].z * mv.m[2][j] + mv.m[3][j] : 0.0f);
            const float n22 = 1.0f / 4194304.0f, hn[3] = {float(int32_t(h[1]) >> 8) * n22, float(int32_t(h[2]) >> 8) * n22, float(int32_t(h[3]) >> 8) * n22};
            float fn[3];
            for (int j = 0; j < 3; j++) fn[j] = hn[0] * mv.m[0][j] + hn[1] * mv.m[1][j] + hn[2] * mv.m[2][j];
            const float l = std::sqrt(fn[0] * fn[0] + fn[1] * fn[1] + fn[2] * fn[2]);
            for (int j = 0; j < 3; j++) bake_polys->push_back(l > 0 ? fn[j] / l : 0.0f);
            bake_polys->push_back(float(nv));
            if (last) return;
            continue;
        }
        s.polygons++;
        if (dump_polys && dump_polys > 0) {
            dump_polys--;
            fprintf(stderr, "poly @%06x: %08x %08x %08x %08x %08x %08x %08x  table[%03x]=%08x\n", addr, h[0], h[1], h[2], h[3], h[4], h[5], h[6],
                    (h[4] >> 8) & 0x7ff, rp->polygon_ram[0x400 + ((h[4] >> 8) & 0x7ff)]);
        }

        uint32_t color;
        if (h[1] & 2) color = (h[4] >> 8) & 0xffffff;
        else {
            uint32_t ci = (h[4] >> 8) & 0x7ff;
            color = rp->polygon_ram[0x400 + ci] & 0xffffff;
        }
        if (s.corners_blue && addr == PE_SELECT_CORNERS && rp == own_rp) color = 0x0000ff;
        if (s.car_corners_blue && addr == PE_CAR_CORNERS && rp == own_rp) color = 0x0000ff;
        static const uint32_t blue_model = getenv("M3_BLUE_MODEL") ? uint32_t(strtoul(getenv("M3_BLUE_MODEL"), nullptr, 16)) : 0;   // debug: that VROM model drawn blue (untextured parts)
        if (blue_model && addr == blue_model) color = 0x0000ff;
        // colour words are RGB with R in bits 16-23; the vertex wants R in the low byte
        uint32_t rgb = ((color >> 16) & 0xff) | (color & 0xff00) | ((color & 0xff) << 16);
        bool opaque = h[6] & 0x800000;
        // translucency: 6 bits, 32 = opaque (bit 23 set means opaque whatever the rest)
        uint32_t trans = opaque ? 32 : ((h[6] >> 18) & 0x3f);
        uint32_t alpha8 = std::min<uint32_t>(255, trans * 255 / 32);
        bool discard_a = h[0] & 0x200, discard_b = h[0] & 0x100;
        if (discard_a && discard_b) { if (last) return; continue; } // not drawn (its vertices still shared)
        if (discard_a) alpha8 /= 2;

        uint32_t tex0 = 0, flags = 0;
        if (h[6] & 0x400) {
            uint32_t tx = ((((h[4] & 0x1f) << 1) | ((h[5] >> 7) & 1)) + tex_off_x) & 0x3f;
            uint32_t ty = ((h[5] & 0x1f) + tex_off_y) & 0x1f;
            uint32_t tw = (h[3] >> 3) & 7, th = h[3] & 7;
            uint32_t fmt = (h[6] >> 7) & 7;
            if (tw >= 6 || th >= 6) { if (last) return; continue; }
            uint32_t page = ((h[4] & 0x40) ? 1 : 0) ^ tex_off_page;
            tex0 = tx | (ty << 6) | (tw << 11) | (th << 14) | (fmt << 17) | ((page + (rp != own_rp ? 2 : 0)) << 20);
            flags |= 1;
            // the polygon's colour tints the texture: every textured polygon (Supermodel's
            // rule, the default), or MAME's: contour polygons always (its
            // draw_scanline_tex_contour; the cars' decals take their colour so), others
            // with header word 3 bit 7 unless the texture holds colours (format 7)
            if (tint_all || (h[6] & 0x80000000u) || (fmt != 7 && (h[3] & 0x80))) flags |= 16;
            // header word 6's top byte 2: the texture's colour inverted (Supermodel's
            // reading, read only; TECHNICAL.md 5 "Decals"): the cars' 4-bit decals
            if (((h[6] >> 24) & 0x7f) == 2) flags |= 1u << 26;
            // the filter may blend across the texture's edge (wrap or mirror)
            // only where these are set; else it stops at the edge texel
            // (Supermodel's reading, read only; TECHNICAL.md 11)
            if (h[3] & 0x80) flags |= 1u << 13;
            if (h[3] & 0x40) flags |= 1u << 14;
        }
        if (h[2] & 2) flags |= 2;
        if (h[2] & 1) flags |= 4;
        if (h[6] & 0x80000000u) flags |= 8;
        bool tex_alpha = (h[6] & 7) != 0;               // translucency mode: the texture's alpha counts
        if (tex_alpha) flags |= 64;
        bool alpha = tex_alpha || !opaque || alpha8 < 255;
        if (alpha) flags |= 32;
        // the translucency layer (word 6 bit 17; Supermodel's "translucency
        // pattern select"): the board keeps two, and in each only the nearest
        // translucent polygon of a pixel; layer 1 drawn that way (vk_renderer:
        // the player car's glass hides the game's shadow under the car, which
        // darkened the cabin floor seen through it; TECHNICAL 5 "Translucency layers")
        if (alpha && (h[6] & 0x20000)) flags |= 1u << 29;
        flags |= ((h[6] >> 11) & 0x1f) << 8;            // light modifier: how much fog the polygon takes (16 = all)
        // specular (word 0 bit 7, coefficient in its top 6 bits; shininess in
        // word 6 bits 5-6): fields as Supermodel's New3D reads them (read only),
        // drawn in the "Enhanced" lighting (TECHNICAL.md 5c)
        if (h[0] & 0x80) flags |= (1u << 15) | (((h[6] >> 5) & 3) << 16) | ((h[0] >> 26) << 18);
        // The AI cars' windows (the maintainer's bug 8): Daytona 2's AI car models
        // (PE and BotE) have plain glass, untextured, colour 997f7f, 26/32
        // opaque, with no reflection, where the player's car has a model of
        // its own glass: the sky texture at 0x109014 (page 1, 128 x 128 at
        // 640, 0), half translucent, specular. Ours draws the AI glass as the
        // player's, its texture laid flat on the axis the polygon faces least
        // (model space: the AI models have no texture coordinates there).
        // TECHNICAL 5 "The AI cars' windows". M3_AI_GLASS=0: the original.
        static const bool ai_glass_on = !getenv("M3_AI_GLASS") || atoi(getenv("M3_AI_GLASS")) != 0;
        int ai_glass = 0;   // 1 a side window (faces x), 2 the front or rear one
        if (ai_glass_on && rp == own_rp && rp->step >= 0x20 && !(h[6] & 0x400) && !opaque && trans == 26 && rgb == 0x997f7f) {
            const float ax = std::fabs(float(int32_t(h[1]) >> 8)), ay = std::fabs(float(int32_t(h[2]) >> 8)), az = std::fabs(float(int32_t(h[3]) >> 8));
            ai_glass = (ax > ay && ax > az) ? 1 : 2;
            tex0 = 0x109014;
            rgb = 0xffffff;
            alpha8 = 0x7f;
            flags = (flags & ~0xff8000u) | 1u | 16u | (1u << 15) | (1u << 16) | (38u << 18);
        }

        if (const char* skip = skip_tex) { // debug: leave out polygons with these tex0 values (hex, comma separated)
            bool hit = false;
            for (const char* q = skip; *q;) { char* e; if (uint32_t(strtoul(q, &e, 16)) == tex0) hit = true; q = (*e == ',') ? e + 1 : e; if (e == q && *q) break; }
            if (hit) { if (last) return; continue; }
        }
        // a vector by the node matrices (rotation part)
        const Mat& t = mv;
        auto rot = [&](float x, float y, float z, float o[3]) {
            o[0] = x * t.m[0][0] + y * t.m[1][0] + z * t.m[2][0];
            o[1] = x * t.m[0][1] + y * t.m[1][1] + z * t.m[2][1];
            o[2] = x * t.m[0][2] + y * t.m[1][2] + z * t.m[2][2];
        };
        float pv[4][3];
        for (int v = 0; v < nv; v++)
            for (int j = 0; j < 3; j++)
                pv[v][j] = cur[v].x * mv.m[0][j] + cur[v].y * mv.m[1][j] + cur[v].z * mv.m[2][j] + mv.m[3][j];
        // face normal (headers 1-3, top 24 bits, 2.22 fixed point): a polygon facing
        // away from the eye is not drawn unless double-sided (then lit from its other side)
        const float n22 = 1.0f / 4194304.0f;
        float fn[3];
        rot(float(int32_t(h[1]) >> 8) * n22, float(int32_t(h[2]) >> 8) * n22, float(int32_t(h[3]) >> 8) * n22, fn);
        bool back = fn[0] * pv[0][0] + fn[1] * pv[0][1] + fn[2] * pv[0][2] > 0;
        static const char* cull_tex = getenv("M3_PRINT_CULL");   // debug: the back-face test of polygons with this tex0 (hex)
        if (cull_tex && strtoul(cull_tex, nullptr, 16) == tex0)
            fprintf(stderr, "cull h %08x %08x %08x %08x %08x %08x %08x node %06x tex0 %05x: n %.3f %.3f %.3f (raw %.3f %.3f %.3f) v0 %.2f %.2f %.2f v1 %.2f %.2f %.2f v2 %.2f %.2f %.2f dot %.3f\n", h[0], h[1], h[2], h[3], h[4], h[5], h[6], node_addr, tex0, fn[0], fn[1], fn[2],
                    float(int32_t(h[1]) >> 8) * n22, float(int32_t(h[2]) >> 8) * n22, float(int32_t(h[3]) >> 8) * n22,
                    pv[0][0], pv[0][1], pv[0][2], pv[1][0], pv[1][1], pv[1][2], pv[2][0], pv[2][1], pv[2][2], fn[0] * pv[0][0] + fn[1] * pv[0][1] + fn[2] * pv[0][2]);
        float side = 1.0f;
        // MAME culls back faces of opaque polygons only (translucent ones such
        // as Daytona 2's windscreen glass are seen from both sides)
        if (back && !no_cull && opaque) {
            if (!(h[1] & 0x10)) { if (last) return; continue; }
            side = -1.0f;
        }
        const bool smooth = h[1] & 0x08, fixed_shade = (h[1] & 0x20) && !smooth;
        if (!(h[6] & 0x10000) && !full_light && !fixed_shade) flags |= 1u << 24;
        // Step 1.5+ light (TECHNICAL 5d "Step 1.5+ light"): the light is not
        // capped at 1 (Step 1.0 boards cap it), and on Step 1.5 polygons
        // without lighting are brightened. On for Step 1.5 memories (Scud and
        // its packs); M3_SM_LIGHT=0 off, =2 Daytona's Step 2.x too (not yet
        // compared with Supermodel's Daytona: the maintainer likes its look now)
        static const int sm_mode = getenv("M3_SM_LIGHT") ? atoi(getenv("M3_SM_LIGHT")) : 1;
        const bool uncapped = sm_mode >= 1 && (rp->step == 0x15 || (sm_mode >= 2 && rp->step > 0x15));
        if (uncapped) flags |= 1u << 27;
        if (smooth) flags |= 1u << 25;
        if (!(h[6] & 0x10000) && !full_light) flags |= 1u << 28;
        // the viewport's flame lights within reach of this polygon (its
        // bounding sphere): the shader looks at those only
        uint32_t lmask = 0;
        if (vp_light_count && (flags & (1u << 28))) {
            float c[3] = {0, 0, 0}, r2 = 0;
            for (int v = 0; v < nv; v++) for (int j = 0; j < 3; j++) c[j] += pv[v][j] / float(nv);
            for (int v = 0; v < nv; v++) {
                const float dx = pv[v][0] - c[0], dy = pv[v][1] - c[1], dz = pv[v][2] - c[2];
                r2 = std::max(r2, dx * dx + dy * dy + dz * dz);
            }
            const float r = std::sqrt(r2);
            for (uint32_t k = 0; k < vp_light_count && k < 32; k++) {
                const float* l = &s.point_lights[size_t(vp_light_first + k) * 8];
                const float dx = l[0] - c[0], dy = l[1] - c[1], dz = l[2] - c[2], reach = l[3] + r;
                if (dx * dx + dy * dy + dz * dz < reach * reach) lmask |= 1u << k;
            }
        }
        SceneVertex out[4];
        for (int v = 0; v < nv; v++) {
            const V& c = cur[v];
            const float* p = pv[v];
            float n[3];
            if (smooth) rot(c.nx, c.ny, c.nz, n);   // per-vertex normals only with smooth shading
            else { n[0] = fn[0]; n[1] = fn[1]; n[2] = fn[2]; }
            float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 0) { n[0] *= side / len; n[1] *= side / len; n[2] *= side / len; }
            float vs = probe_sun, va = probe_amb;   // this vertex's sun and ambient scales
            if (inst_light && pidx < inst_polys) {
                const uint8_t* q = inst_light + (size_t(pidx) * 4 + v) * 2;
                scenery_scales(q[0] / 255.0f, q[1] / 255.0f, vs, va);
            }
            float intensity = 1.0f;
            if (!(h[6] & 0x10000) && !full_light) {
                float d;
                if (fixed_shade) d = (h[0] & 0x80) ? float(c.xb) / 255.0f : float(int8_t(c.xb)) / 127.0f;
                else d = n[0] * light[0] + n[1] * light[1] + n[2] * light[2];
                d = std::clamp(d, 0.0f, 1.0f);
                intensity = std::max(d * light_intensity * vs + ambient * va, 0.0f);
                if (!uncapped) intensity = std::min(intensity, 1.0f);
            } else if (uncapped && rp->step == 0x15 && !full_light) {
                const float fs = (h[0] & 0x80) ? float(c.xb) / 255.0f : float(int8_t(c.xb)) / 127.0f;
                intensity = (h[1] & 0x20) ? 1.0f + fs + ambient : 1.5f;
            }
            if ((h[6] & 0x10000) && alpha && rp == own_rp) intensity *= probe_self;
            SceneVertex& o = out[v];
            o.pos[0] = p[0]; o.pos[1] = p[1]; o.pos[2] = p[2];
            o.normal[0] = n[0]; o.normal[1] = n[1]; o.normal[2] = n[2];
            o.uv[0] = c.u * uvscale; o.uv[1] = c.v * uvscale;
            if (ai_glass == 1) {   // a side window: along the car, up (texels, centred on model 0x13cf42's)
                o.uv[0] = 64.0f + (c.z - 1.08f) * AI_GLASS_TEXELS; o.uv[1] = 64.0f + (c.y - 0.35f) * AI_GLASS_TEXELS;
            } else if (ai_glass == 2) {   // the rear (z < 0.5) or front window: across, along
                o.uv[0] = 64.0f + c.x * AI_GLASS_TEXELS; o.uv[1] = 64.0f + (c.z - (c.z < 0.5f ? -0.48f : 1.45f)) * AI_GLASS_TEXELS;
            }
            o.shade = intensity;
            o.color = rgb | (alpha8 << 24);
            o.tex0 = tex0;
            o.flags = flags;
            o.probe[0] = vs; o.probe[1] = va;
            o.lights = lmask;
        }
        auto& dst = alpha ? s.alpha : s.opaque;
        for (int v = 2; v < nv; v++) {
            dst.push_back(out[0]);
            dst.push_back(out[v - 1]);
            dst.push_back(out[v]);
        }
        if (last) return;
    }
}

void Walker::viewport(int pri, uint32_t addr, int depth) {
    const uint32_t* node = mem(addr, 0x30);   // (repointed for a moment by M3_VP_LIGHT_FROM)
    if (!node || depth > 32) return;
    uint32_t next = node[1];
    if (next != 0x01000000 && next != 0) viewport(pri, next, depth + 1);
    if (int((node[0] >> 3) & 3) != pri) return;
    toys_drawn = 0;
    // (cars are walked in viewports of their own, not the course's: any below the HUD's level)
    pack_lit = baked_light && dome && dome->own_light && !dome->probes.empty() && pri < 3;
    probe_self = 1.0f;
    if (pack_lit && dome->nearest >= 0 && size_t(dome->nearest) < dome->samples()) {
        const float* q = &dome->probes[(size_t(dome->nearest) * DomePack::LANES + DomePack::LANES / 2) * DomePack::PROBE];
        float ks;
        if (q[4] >= 0) scenery_scales(q[3], q[4], ks, probe_self);
    }

    SceneViewport v{};
    v.priority = pri;
    v.x = float(node[26] & 0xffff) / 16.0f;
    v.y = float((node[26] >> 16) & 0xffff) / 16.0f;
    v.w = float(node[20] & 0xffff) / 4.0f;
    v.h = float((node[20] >> 16) & 0xffff) / 4.0f;
    // frustum from the clip plane normals, words 12-19: each plane's (x or y,
    // z) normal gives the tangent of its side at unit depth directly. MAME
    // takes the plane's angle and halves it (tan(a/2), shown as 2 tan(a/2)),
    // which for the 40-degree full-screen views spreads the 3D 15% too wide
    // and 9% too tall: the course select's corners missed their cards and the
    // attract's 3D wheel its frame (TECHNICAL 5c); Scud Race's 50-degree views
    // 28% too big, its course map over its viewport's sides (TECHNICAL 14). Words 8 and 9 hold the same
    // as 1 / (left + right) and 1 / (top + bottom). Left and right differ in
    // the selects' sub-rectangle viewports (word 11 = left / (left + right),
    // the eye's place across the viewport, 0.383 for AT/MT's plates): the
    // picture's centre sits there, not in the middle (TECHNICAL 5c
    // "Off-centre frustums"). Top and bottom have been equal (word 10 0.5):
    // taken as centred.
    float l = f32(node[12]) / f32(node[13]), rr = f32(node[16]) / -f32(node[17]);
    float t = f32(node[14]) / f32(node[15]), b = f32(node[18]) / -f32(node[19]);
    if (!(l + rr > 1e-6f) || !std::isfinite(l + rr)) l = rr = 1.0f;
    if (!(t + b > 1e-6f) || !std::isfinite(t + b)) t = b = 1.0f;
    // the shader takes x * sx / 2 (sx = 2 / tangent: clip x = x / tangent)
    v.sx = 4.0f / (l + rr);
    v.sy = 4.0f / (t + b);
    v.cx = (l - rr) / (l + rr);
    if (getenv("M3_PRINT_FRUSTUM"))   // debug
        fprintf(stderr, "frustum pri %d %gx%g at %g,%g: tangents l %g r %g t %g b %g; w8-11 %g %g %g %g\n", pri, v.w, v.h, v.x, v.y, l, rr, t, b,
                f32(node[8]), f32(node[9]), f32(node[10]), f32(node[11]));
    matrix_base = node[22];
    // sun vector (words 5, 6, 4 = x, y, z) is in the Real3D's eye space, z into the screen;
    // ours has z out of it (w = -z), so z is negated (MAME leaves it as it is)
    static const uint32_t light_from = getenv("M3_VP_LIGHT_FROM") ? uint32_t(strtoul(getenv("M3_VP_LIGHT_FROM"), nullptr, 16)) : 0;   // debug: every viewport lit as that one (sun, intensity, ambient)
    const uint32_t* const own_node = node;
    if (light_from) if (const uint32_t* ln = mem(light_from, 0x30)) node = ln;
    light[0] = f32(node[5]); light[1] = f32(node[6]); light[2] = -f32(node[4]);
    light_intensity = f32(node[7]);
    if (!std::isfinite(light_intensity)) light_intensity = 0;
    light_intensity = std::clamp(light_intensity, 0.0f, 1.0f);
    if (getenv("M3_SUN_MAME")) light[2] = -light[2]; // debug: MAME's sign
    ambient = float(uint8_t(node[36] >> 8)) / 255.0f;
    node = own_node;
    // fog: colour word 0x22, density 0x23 (1 / (end - start); huge = off), start and
    // ambient in 0x25
    v.fog[0] = float((node[0x22] >> 16) & 0xff) / 255.0f;
    v.fog[1] = float((node[0x22] >> 8) & 0xff) / 255.0f;
    v.fog[2] = float(node[0x22] & 0xff) / 255.0f;
    v.fog_density = std::fabs(f32(node[0x23]));
    if (!(v.fog_density < 99999.0f)) v.fog_density = 0;
    v.fog_start = float(int16_t(node[0x25] & 0xffff)) / 255.0f;
    v.fog_ambient = float((node[0x25] >> 16) & 0xff) / 255.0f;
    for (int j = 0; j < 3; j++) v.sun[j] = light[j];
    v.sun_intensity = light_intensity; v.ambient = ambient;
    // the spotlight: colour index word 0x20 bits 11-13 (RGB, one bit each; 0
    // off); the place (13.3 fixed point, signed) and size (16 bits: the radius
    // 2047 / size pixels) in 0x1E (x) and 0x1D (y); 0x21 the start's
    // reciprocal, 0x1F the extent (read in MAME's notes and Supermodel; our code)
    {
        static const bool no_spot = getenv("M3_NO_SPOT") != nullptr;   // debug: not drawn
        const uint32_t ci = no_spot ? 0 : (node[0x20] >> 11) & 7;
        v.spot_rgb[0] = (ci & 4) ? 1.0f : 0.0f; v.spot_rgb[1] = (ci & 2) ? 1.0f : 0.0f; v.spot_rgb[2] = (ci & 1) ? 1.0f : 0.0f;
        v.spot_x = float(int16_t(node[0x1e] & 0xffff)) / 8.0f;
        v.spot_y = float(int16_t(node[0x1d] & 0xffff)) / 8.0f;
        v.spot_rx = std::round(2047.0f / std::max(1.0f, float(node[0x1e] >> 16)));
        v.spot_ry = std::round(2047.0f / std::max(1.0f, float(node[0x1d] >> 16)));
        const float inv_start = f32(node[0x21]);
        v.spot_start = (std::isfinite(inv_start) && inv_start != 0.0f) ? 1.0f / inv_start : 0.0f;
        v.spot_extent = f32(node[0x1f]);
        if (!std::isfinite(v.spot_start) || !std::isfinite(v.spot_extent)) v.spot_rgb[0] = v.spot_rgb[1] = v.spot_rgb[2] = 0;
    }
    static const bool print_vpl = getenv("M3_PRINT_VPL") != nullptr;   // debug: every viewport's light and spotlight words (0x1D-0x21)
    if (print_vpl)
        fprintf(stderr, "vpl %06x pri %d %gx%g sun %.3f %.3f %.3f x%.3f amb %.3f fog %.3f %.3f %.3f d %g s %.3f a %.3f spot %08x %08x %08x %08x %08x\n",
                addr, pri, v.w, v.h, light[0], light[1], light[2], light_intensity, ambient, v.fog[0], v.fog[1], v.fog[2], v.fog_density,
                v.fog_start, v.fog_ambient, node[0x1d], node[0x1e], node[0x1f], node[0x20], node[0x21]);
    cur_vp = v;
    live_vp = &v;
    load_matrix(0, coord);
    if (getenv("M3_PRINT_FRUSTUM"))   // debug
        fprintf(stderr, "  matrix 0: %g %g %g / %g %g %g / %g %g %g / %g %g %g\n", coord.m[0][0], coord.m[0][1], coord.m[0][2],
                coord.m[1][0], coord.m[1][1], coord.m[1][2], coord.m[2][0], coord.m[2][1], coord.m[2][2], coord.m[3][0], coord.m[3][1], coord.m[3][2]);
    Mat c{};
    c.m[0][0] = coord.m[0][1];
    c.m[1][1] = coord.m[1][2];
    c.m[2][2] = -coord.m[2][0];
    c.m[3][3] = 1;
    coord = c;
    // SB's special cars (TECHNICAL 15): in the near chase view the world's
    // camera goes where Scud's chase camera sits for that toy (up and back
    // for the bus, nearer for the cat), from where the toy was the picture
    // before; the HUD's viewports (priority 3) stay
    player_toy_pushed = false;
    if (pri < 3 && s.player_toy >= 0 && dome && dome->toy_cam.size() == 256 * 3 && player_toy_build + 2 >= toy_build && player_toy_build != ~0u) {
        const float* e = &dome->toy_cam[size_t(s.player_toy & 255) * 3];
        const float* q = player_toy_at;
        const float d = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        if (s.player_toy_goal && q[2] < 0 && d > 0.05f && d < 12.0f && e[2] > 1.0f) {
            // the goal's orbit (GOAL! on; Daytona's camera circles its car 1.6-5.1
            // away): the eye pushed out along its line to the toy, the orbit as
            // much wider as Scud's chase camera is for that toy, never nearer
            // than 0.85 of that camera's distance nor 3 (the bus is 9.6 long,
            // 3.4 tall, the tank 3.7 long: the eye was inside them)
            const float scud = std::sqrt(e[1] * e[1] + e[2] * e[2]);
            const float k = std::max(std::max(1.0f, scud / 4.25f), std::max(3.0f, 0.85f * scud) / d);
            for (int j = 0; j < 3; j++) coord.m[3][j] = (k - 1) * q[j];
            player_toy_pushed = true;
        } else if (!s.player_toy_goal && q[2] < 0 && d > 3.0f && d < 12.0f && e[2] > 1.0f) {
            // Daytona's far chase (VIEW4, ~6.6 away; the near one ~4.2) as much farther
            const float k = std::max(1.0f, d / 4.25f);
            coord.m[3][1] = k * e[1] - q[1];   // (y grows downward here)
            coord.m[3][2] = -k * e[2] - q[2];
        }
    }

    v.first_opaque = uint32_t(s.opaque.size());
    v.first_alpha = uint32_t(s.alpha.size());
    const size_t first_instance = s.instances.size();
    vp_lights_done = false;
    vp_light_first = vp_light_count = 0;
    vp_addr = addr; vp_pri = uint32_t(pri); node_addr = 0; top_node = 0;
    sp = 0;
    stack[0] = identity();
    list_depth = 0;
    if (const char* d = getenv("M3_DUMP_VP"))      // debug: print this viewport's polygon headers
        dump_polys = atoi(d) == vp_index ? 100000 : 0;
    toy_parent_ok = false;
    link(node[2]);
    draw_lost_toys();
    live_vp = nullptr;
    v.opaque_count = uint32_t(s.opaque.size()) - v.first_opaque;
    v.first_light = vp_light_first; v.light_count = vp_light_count;
    v.alpha_count = uint32_t(s.alpha.size()) - v.first_alpha;
    bool keep = true;
    if (const char* only = getenv("M3_ONLY_VP")) keep = atoi(only) == vp_index; // debug: one viewport alone
    if (v.opaque_count || v.alpha_count) vp_index++;
    if (!keep) { s.opaque.resize(v.first_opaque); s.alpha.resize(v.first_alpha); s.instances.resize(first_instance); return; }
    if (v.opaque_count || v.alpha_count) s.viewports.push_back(v);
}
}

bool scene_tint_all = true;
void pack_polys(const DomePack& pack, size_t i, std::vector<float>& polys) {
    polys.clear();
    Scene s;
    Walker w{&pack.mem, s};
    w.own_rp = nullptr;
    w.no_cull = true;
    w.coord = identity();
    w.bake_polys = &polys;
    w.sp = 1;
    w.stack[0] = identity();
    Mat rel = identity();
    const float* m = &pack.mats[i * 12];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++) rel.m[r][c] = m[r * 3 + c];
    w.stack[1] = rel;
    w.node_depth = 0;
    w.inject_depth = 1;
    w.block(pack.sections[i]);
}

void pack_flames(const DomePack& pack, std::vector<float>& out) {
    out.clear();
    auto flame = [](uint32_t n) { return (n >= 0x34C3E && n < 0x34D75) || (n >= 0x35008 && n < 0x3512B); };
    Scene s;
    Walker w{&pack.mem, s};
    w.own_rp = nullptr;
    w.no_cull = true;
    w.coord = identity();
    for (size_t i = 0; i < pack.sections.size(); i++) {
        if (!flame(pack.sections[i])) continue;
        s.opaque.clear(); s.alpha.clear(); s.instances.clear(); s.nodes = 0;
        w.sp = 1;
        w.stack[0] = identity();
        Mat rel = identity();
        const float* m = &pack.mats[i * 12];
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 3; c++) rel.m[r][c] = m[r * 3 + c];
        w.stack[1] = rel;
        w.node_depth = 0;
        w.inject_depth = 1;
        w.block(pack.sections[i]);
        float c[3] = {0, 0, 0};
        size_t n = 0;
        for (const auto* v : {&s.opaque, &s.alpha})
            for (const SceneVertex& x : *v) { for (int j = 0; j < 3; j++) c[j] += x.pos[j]; n++; }
        if (!n) continue;
        for (float& x : c) x /= float(n);
        bool seen = false;   // one light a place (a flame steps through its nodes where it stands)
        for (size_t k = 0; k < out.size() && !seen; k += 3)
            seen = (out[k] - c[0]) * (out[k] - c[0]) + (out[k + 1] - c[1]) * (out[k + 1] - c[1]) + (out[k + 2] - c[2]) * (out[k + 2] - c[2]) < 4.0f;
        if (!seen) out.insert(out.end(), c, c + 3);
    }
    if (getenv("M3_PRINT_FLAMES")) {   // debug: the flames found
        fprintf(stderr, "flames: %zu places\n", out.size() / 3);
        for (size_t k = 0; k < out.size(); k += 3) fprintf(stderr, "  flame %.1f %.1f %.1f\n", out[k], out[k + 1], out[k + 2]);
    }
}
std::atomic<bool> scene_car_shadow{false};
std::atomic<bool> scene_baked_light{true};
std::atomic<bool> scene_flame_light{true};

// the pack's still scenery as world triangles for the light bake (light_bake.h)
void pack_triangles(const DomePack& pack, std::vector<float>& tri, std::vector<uint8_t>& self_lit) {
    tri.clear(); self_lit.clear();
    Scene s;
    Walker w{&pack.mem, s};
    w.own_rp = nullptr;          // all of it the pack's
    w.no_cull = true;            // both sides of every polygon block light
    w.full_light = false;
    w.coord = identity();
    size_t moving = 0, far = 0, opaque = 0, alpha = 0;
    for (size_t i = 0; i < pack.sections.size(); i++) {
        const uint32_t node = pack.sections[i];
        if (i < pack.moving.size() && pack.moving[i]) { moving++; continue; }
        if ((node >= SCUD_BACKDROP_LO && node < SCUD_BACKDROP_HI) || (node >= SCUD_SEA_LO && node < SCUD_SEA_HI)) { far++; continue; }   // the far backdrop (the sky round the course), the sea
        s.opaque.clear(); s.alpha.clear(); s.instances.clear(); s.nodes = 0;
        w.sp = 1;
        w.stack[0] = identity();
        Mat rel = identity();
        const float* m = &pack.mats[i * 12];
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 3; c++) rel.m[r][c] = m[r * 3 + c];
        w.stack[1] = rel;
        w.node_depth = 0;
        w.inject_depth = 1;
        w.block(node);
        auto take = [&](const std::vector<SceneVertex>& v, bool cutouts_only) {
            for (size_t k = 0; k + 2 < v.size(); k += 3) {
                if (cutouts_only && !(v[k].flags & 8)) continue;   // see-through: only cut-out (contour) polygons block
                for (int j = 0; j < 3; j++) tri.insert(tri.end(), v[k + j].pos, v[k + j].pos + 3);
                self_lit.push_back((v[k].flags & (1u << 28)) ? 0 : 1);
            }
        };
        take(s.opaque, false);
        take(s.alpha, true);
        opaque += s.opaque.size() / 3; alpha += s.alpha.size() / 3;
    }
    if (getenv("M3_PRINT_BAKE"))   // debug: what the bake sees
        fprintf(stderr, "bake: %zu instances (%zu moving, %zu backdrop / sea left out), %zu opaque + %zu see-through triangles walked, %zu kept\n",
                pack.sections.size(), moving, far, opaque, alpha, self_lit.size());
}

void Scene::build(const Real3D& r, int dump) {
    toy_build++;
    std::copy(std::begin(car_tops[0]), std::end(car_tops[0]), car_tops[1]);
    std::fill(std::begin(car_tops[0]), std::end(car_tops[0]), 0u);
    static const bool print_toys = getenv("M3_PRINT_TOYS") != nullptr;   // debug: pictures apart in the toys' printout
    if (print_toys && !toy_cars.empty()) fprintf(stderr, "toys: picture %u\n", toy_build);
    opaque.clear();
    alpha.clear();
    viewports.clear();
    instances.clear();
    point_lights.clear();
    models = polygons = nodes = 0;
    dome_drawn = false;
    sky_x = -1;
    Walker w{&r, *this};
    w.own_rp = &r;
    w.dome = dome;
    w.dump_polys = dump;
    for (int pri = 0; pri < 4; pri++) w.viewport(pri, 0x800000, 0);
}

namespace {
// inverse of an affine row-vector matrix (3x3 part and translation row)
bool affine_inverse(const float (&m)[4][3], float o[4][3]) {
    float c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1];
    float c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2];
    float c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    float det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (!(std::fabs(det) > 1e-12f)) return false;
    float id = 1.0f / det;
    o[0][0] = c00 * id;
    o[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    o[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    o[1][0] = c01 * id;
    o[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    o[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    o[2][0] = c02 * id;
    o[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    o[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    for (int j = 0; j < 3; j++) o[3][j] = -(m[3][0] * o[0][j] + m[3][1] * o[1][j] + m[3][2] * o[2][j]);
    return true;
}
void affine_mul(const float a[4][3], const float b[4][3], float o[4][3]) {
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 3; j++)
            o[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + (i == 3 ? b[3][j] : 0.0f);
}
// a jump too big for motion between two pictures (a camera cut, an object
// moved to another place): the translation changed by more than 35% of its
// distance from the eye (2), or only the 3x3 part by more than 35% (1: a part
// turning fast in place, such as a tyre spinning ~250 degrees a frame at race
// speed: its place still moves with its car, its rotation is the new one's)
int jumped(const float a[4][3], const float b[4][3]) {
    float dt = 0, ta = 0, tb = 0, dr = 0, rb = 0;
    for (int j = 0; j < 3; j++) {
        dt += (a[3][j] - b[3][j]) * (a[3][j] - b[3][j]);
        ta += a[3][j] * a[3][j];
        tb += b[3][j] * b[3][j];
        for (int i = 0; i < 3; i++) { dr += (a[i][j] - b[i][j]) * (a[i][j] - b[i][j]); rb += b[i][j] * b[i][j]; }
    }
    const float k = 0.35f * 0.35f;
    if (dt > k * std::max({ta, tb, 1e-6f})) return 2;
    return dr > k * std::max(rb, 1e-12f) ? 1 : 0;
}
}

void Scene::record(const Real3D& r, SectionRecord& rec) {
    Scene tmp;
    Walker w{&r, tmp};
    w.own_rp = &r;
    w.rec = &rec;
    rec.nodes.clear();
    rec.rel.clear();
    rec.have_cam = false;
    rec.have_light = false;
    rec.obj_nodes.clear();
    rec.obj_rel.clear();
    rec.obj_at.clear();
    for (int pri = 0; pri < 4; pri++) w.viewport(pri, 0x800000, 0);
    // the camera: the parent matrix most sections share (BotE's sections under
    // the viewport itself); every section's matrix made relative to it
    const size_t n = rec.nodes.size();
    if (!n) return;
    auto at = [&](size_t i) { Mat m = identity(); for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) m.m[r][c] = rec.rel[i * 12 + r * 3 + c]; return m; };
    auto same = [&](size_t a, size_t b) { for (int k = 0; k < 12; k++) if (std::fabs(rec.rel[a * 12 + k] - rec.rel[b * 12 + k]) > 1e-3f) return false; return true; };
    size_t best = 0, best_count = 0;
    for (size_t i = 0; i < n && i < 64; i++) {   // the first sections are enough to find the commonest
        size_t c = 0;
        for (size_t j = 0; j < n; j++) c += same(i, j);
        if (c > best_count) { best_count = c; best = i; }
    }
    const Mat cam = at(best);
    camera_pos(cam, rec.cam);
    rec.have_cam = true;
    Mat inv;
    if (!affine_inv(cam, inv)) { rec.have_cam = false; return; }
    // the lighting: each viewport's sun into world space (view = world * cam
    // * coord); a viewport whose sun jumps from frame to frame while the world
    // stays (Scud MEDIUM's 8003a0: a light turning round the vertical every
    // ~10 frames, its temple's) is passed over for a steady one; of those, the
    // one with the most sections (TECHNICAL 15, "Scud MEDIUM's pulsing light")
    rec.calls++;
    const SectionRecord::VpSun* pick = nullptr;
    const Walker::RecLight* pick_light = nullptr;
    static const bool print = getenv("M3_PRINT_REC_LIGHT") != nullptr;   // debug: each viewport's sections and world sun
    if (print) fprintf(stderr, "rec light: camera %.1f %.1f %.1f", rec.cam[0], rec.cam[1], rec.cam[2]);
    for (const auto& r : w.rec_lights) {
        Mat cv = mul(cam, r.coord), ci;
        cv.m[3][0] = cv.m[3][1] = cv.m[3][2] = 0;
        if (!affine_inv(cv, ci)) continue;
        float ws[3];
        sun_to(r.light, ci, ws);
        auto& v = rec.vp_sun[r.vp];
        if (v.call + 1 == rec.calls) {
            v.jump += std::sqrt((ws[0] - v.sun[0]) * (ws[0] - v.sun[0]) + (ws[1] - v.sun[1]) * (ws[1] - v.sun[1]) + (ws[2] - v.sun[2]) * (ws[2] - v.sun[2]));
            v.frames++;
        }
        std::copy(ws, ws + 3, v.sun);
        v.call = rec.calls;
        if (print) fprintf(stderr, " | vp %06x %zu: %.3f %.3f %.3f a %.3f%s", r.vp, r.count, ws[0], ws[1], ws[2], r.light[4], v.animated() ? " animated" : "");
        static const bool keep_animated = getenv("M3_REC_KEEP_ANIMATED") != nullptr;   // debug: an animated light not passed over (most sections wins)
        const bool pa = !keep_animated && pick && pick->animated(), va = !keep_animated && v.animated();
        if (!pick || (pa && !va) || (pa == va && r.count > pick_light->count)) { pick = &v; pick_light = &r; }
    }
    if (print) fprintf(stderr, "\n");
    if (pick) {
        std::copy(pick_light->light, pick_light->light + 11, rec.light);
        std::copy(pick->sun, pick->sun + 3, rec.light);
        rec.have_light = true;
    }
    for (size_t i = 0; i < n; i++) {
        Mat rel = mul(at(i), inv);
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 3; c++) rec.rel[i * 12 + r * 3 + c] = rel.m[r][c];
    }
    // the objects the same way (their matrices and origins into world space)
    for (size_t i = 0; i < rec.obj_nodes.size(); i++) {
        Mat m = identity();
        for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) m.m[r][c] = rec.obj_rel[i * 12 + r * 3 + c];
        Mat rel = mul(m, inv);
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 3; c++) rec.obj_rel[i * 12 + r * 3 + c] = rel.m[r][c];
        float* o = &rec.obj_at[i * 3];
        float w[3];
        for (int j = 0; j < 3; j++) w[j] = o[0] * inv.m[0][j] + o[1] * inv.m[1][j] + o[2] * inv.m[2][j] + inv.m[3][j];
        for (int j = 0; j < 3; j++) o[j] = w[j];
    }
}

void scene_sections(std::unordered_map<uint64_t, uint32_t>* out) { sections_out = out; }

bool scene_between(const Scene& prev, const Scene& cur, float t, Scene& out) {
    if (&prev == &cur || t >= 1.0f || cur.instances.empty() || prev.instances.empty()) return false;
    const auto between_t0 = std::chrono::steady_clock::now();
    t = std::max(t, 0.0f);
    // prev's instances by key, in order (a key drawn twice: matched in turn)
    thread_local std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> first;   // key -> (first index, taken)
    thread_local std::vector<uint32_t> next_same;
    first.clear();
    next_same.assign(prev.instances.size(), ~0u);
    for (uint32_t i = uint32_t(prev.instances.size()); i-- > 0;) {
        auto [it, fresh] = first.try_emplace(prev.instances[i].key, i, 0u);
        if (!fresh) { next_same[i] = it->second.first; it->second.first = i; }
    }
    thread_local std::vector<int32_t> match;   // cur instance -> prev instance, or -1
    match.assign(cur.instances.size(), -1);
    thread_local std::vector<uint8_t> spin;   // cur instance: only its rotation jumped
    spin.assign(cur.instances.size(), 0);
    thread_local std::vector<uint32_t> vp_matched, vp_jumped;
    vp_matched.assign(cur.viewports.size(), 0);
    vp_jumped.assign(cur.viewports.size(), 0);
    size_t matched = 0, spun = 0;
    thread_local std::vector<uint8_t> taken;
    taken.assign(prev.instances.size(), 0);
    static const bool print_smooth = getenv("M3_PRINT_SMOOTH") != nullptr;   // debug
    for (size_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        auto it = first.find(c.key);
        if (it == first.end() || it->second.first == ~0u) continue;
        // of prev's untaken instances of this key, the nearest in place (up
        // to 64 looked at): a pack's still objects come in an order that
        // changes as its nearest samples do, and matched in turn two of Scud
        // BEGINNER DAY's eight bridge lamps swapped, the in-between picture
        // sliding them across the road (TECHNICAL 15)
        uint32_t j = it->second.first, best = j;
        float bd = INFINITY;
        static const int look = getenv("M3_SMOOTH_IN_TURN") ? 1 : 64;   // debug: matched in turn, as before (compare)
        for (int n = 0; j != ~0u && n < look; j = next_same[j], n++) {
            if (taken[j]) continue;
            const float* a = prev.instances[j].m[3];
            const float d = (a[0] - c.m[3][0]) * (a[0] - c.m[3][0]) + (a[1] - c.m[3][1]) * (a[1] - c.m[3][1]) + (a[2] - c.m[3][2]) * (a[2] - c.m[3][2]);
            if (d < bd) { bd = d; best = j; }
        }
        if (bd == INFINITY) continue;   // (the first 64 all taken)
        j = best;
        taken[j] = 1;
        while (it->second.first != ~0u && taken[it->second.first]) it->second.first = next_same[it->second.first];
        if (c.viewport >= cur.viewports.size()) continue;
        match[i] = int32_t(j);
    }
    // a key drawn more than once near a thing drawn once (the player car's
    // wheels: one model each side, front and rear, the body once): matched
    // again by where each would have been in the frame before moving with
    // that thing. By place on the screen alone the front wheel was matched
    // now and then to the rear one (the camera moving past the car), the
    // in-between picture drawing a wheel between the axles (TECHNICAL 5b
    // "Smoothing: the player car's wheels swapped")
    static const bool no_rematch = getenv("M3_SMOOTH_NO_REMATCH") != nullptr;   // debug: as before
    const auto rematch_t0 = std::chrono::steady_clock::now();
    if (!no_rematch) {
        // each key's count in both frames, by sorted lists (no hashing: the
        // window's picture thread does this every picture)
        thread_local std::vector<uint64_t> ck, pk;
        ck.clear(); pk.clear();
        for (const SceneInstance& c : cur.instances) ck.push_back(c.key);
        for (const SceneInstance& p : prev.instances) pk.push_back(p.key);
        std::sort(ck.begin(), ck.end());
        std::sort(pk.begin(), pk.end());
        auto count = [](const std::vector<uint64_t>& v, uint64_t k) {
            auto r = std::equal_range(v.begin(), v.end(), k);
            return size_t(r.second - r.first);
        };
        // the keys to match again (drawn 2-8 times in both frames, matched),
        // and the instances drawn once in both frames (their places)
        thread_local std::vector<uint32_t> again, once;
        again.clear(); once.clear();
        for (uint32_t i = 0; i < cur.instances.size(); i++) {
            if (match[i] < 0) continue;
            const uint64_t k = cur.instances[i].key;
            const size_t n = count(ck, k);
            if (n == 1) { if (count(pk, k) == 1) once.push_back(i); }
            else if (n <= 8 && count(pk, k) == n) again.push_back(i);
        }
        if (print_smooth) fprintf(stderr, "smooth: %zu again, %zu once, %.3f ms\n", again.size(), once.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - rematch_t0).count());
        std::stable_sort(again.begin(), again.end(), [&](uint32_t x, uint32_t y) { return cur.instances[x].key < cur.instances[y].key; });
        for (size_t g = 0, ge; g < again.size(); g = ge) {
            for (ge = g; ge < again.size() && cur.instances[again[ge]].key == cur.instances[again[g]].key; ge++) {}
            const uint32_t* members = &again[g];
            const size_t nm = ge - g;
            if (nm < 2) continue;
            // the nearest instance drawn once in both frames (any viewport:
            // the body of the same car), within 4 units: it gives the motion
            float pm_pred[8][4][3];
            bool ok = true;
            for (size_t m = 0; m < nm && ok; m++) {
                const SceneInstance& c = cur.instances[members[m]];
                int32_t u_best = -1;
                float ud = 16.0f;
                for (uint32_t u : once) {
                    const float* q = cur.instances[u].m[3];
                    const float d = (q[0] - c.m[3][0]) * (q[0] - c.m[3][0]) + (q[1] - c.m[3][1]) * (q[1] - c.m[3][1]) + (q[2] - c.m[3][2]) * (q[2] - c.m[3][2]);
                    if (d < ud) { ud = d; u_best = int32_t(u); }
                }
                float inv[4][3], k[4][3];
                if (u_best < 0 || !affine_inverse(cur.instances[size_t(u_best)].m, inv)) { ok = false; break; }
                affine_mul(inv, prev.instances[size_t(match[size_t(u_best)])].m, k);
                affine_mul(c.m, k, pm_pred[m]);
            }
            if (!ok) continue;
            // the group's prev instances, given out again nearest first
            thread_local std::vector<int32_t> pool;
            pool.clear();
            for (size_t m = 0; m < nm; m++) pool.push_back(match[members[m]]);
            for (size_t m = 0; m < nm; m++) {
                size_t best = 0;
                float bd2 = INFINITY;
                for (size_t q = 0; q < pool.size(); q++) {
                    if (pool[q] < 0) continue;
                    const float* a = prev.instances[size_t(pool[q])].m[3];
                    const float d = (a[0] - pm_pred[m][3][0]) * (a[0] - pm_pred[m][3][0]) + (a[1] - pm_pred[m][3][1]) * (a[1] - pm_pred[m][3][1]) +
                                    (a[2] - pm_pred[m][3][2]) * (a[2] - pm_pred[m][3][2]);
                    if (d < bd2) { bd2 = d; best = q; }
                }
                match[members[m]] = pool[best];
                pool[best] = -1;
            }
        }
    }
    if (print_smooth)
        fprintf(stderr, "smooth: rematch %.3f ms (%zu instances)\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - rematch_t0).count(), cur.instances.size());
    for (size_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        if (match[i] < 0) continue;
        const SceneInstance& p = prev.instances[size_t(match[i])];
        matched++;
        vp_matched[c.viewport]++;
        const int jump = jumped(p.m, c.m);
        if (jump) vp_jumped[c.viewport]++;
        if (jump == 2) { match[i] = -1; if (print_smooth) { float d2 = c.m[3][0]*c.m[3][0]+c.m[3][1]*c.m[3][1]+c.m[3][2]*c.m[3][2]; fprintf(stderr, "smooth jump: vp %u key %llx dist %.1f\n", c.viewport, (unsigned long long)c.key, std::sqrt(d2)); } }
        else if (jump == 1) { spin[i] = 1; spun++; }
    }
    if (print_smooth)
        fprintf(stderr, "smooth: %zu of %zu instances matched (prev %zu), %zu turned too far (place only)\n", matched, cur.instances.size(), prev.instances.size(), spun);
    if (!matched) return false;
    // the camera's own motion per viewport: for still scenery inv(M_B) * M_A is
    // the same for every instance (the world-to-view change), whatever its own
    // matrix; the commonest one among the matched gives a new or jumped
    // instance (a piece of road come into the list, a level of detail
    // switched) its place in the frame before, so it moves with its
    // neighbours instead of sitting at the new frame's place (cracks one
    // refresh long: the shards seen in Scud's road)
    thread_local std::vector<std::array<float, 12>> back;   // cur instance -> inv(M_B) * M_A
    thread_local std::vector<std::vector<uint32_t>> vp_list;
    thread_local std::vector<int32_t> vp_back;   // viewport -> index into back, or -1
    back.resize(cur.instances.size());
    vp_list.assign(cur.viewports.size(), {});
    vp_back.assign(cur.viewports.size(), -1);
    for (size_t i = 0; i < cur.instances.size(); i++) {
        if (match[i] < 0 || spin[i]) continue;
        const SceneInstance& c = cur.instances[i];
        float inv[4][3], d[4][3];
        if (!affine_inverse(c.m, inv)) continue;
        affine_mul(inv, prev.instances[size_t(match[i])].m, d);
        std::memcpy(back[i].data(), d, sizeof d);
        vp_list[c.viewport].push_back(uint32_t(i));
    }
    for (size_t v = 0; v < cur.viewports.size(); v++) {
        const auto& L = vp_list[v];
        if (L.size() < 4) continue;
        auto same = [&](uint32_t a, uint32_t b) {
            for (int k = 0; k < 12; k++) {
                const float tol = k < 9 ? 2e-3f : 2e-3f * (1.0f + std::fabs(back[a][k]));
                if (std::fabs(back[a][k] - back[b][k]) > tol) return false;
            }
            return true;
        };
        size_t best = 0, best_n = 0;
        const size_t step = std::max<size_t>(1, L.size() / 32);
        for (size_t a = 0; a < L.size(); a += step) {
            size_t n = 0;
            for (size_t b = 0; b < L.size(); b += step) n += same(L[a], L[b]);
            if (n > best_n) { best_n = n; best = a; }
        }
        const size_t samples = (L.size() + step - 1) / step;
        if (best_n * 2 > samples) vp_back[v] = int32_t(L[best]);   // most of the viewport is still scenery
    }
    // a pair that moved in the world much more than a car can in a frame is
    // two things, not one: Scud MEDIUM's flames switched on and off as the
    // pack's playhead changes sample (and a key's instances matched by
    // nearest place), the in-between picture slid one flame over to the
    // other's brazier (TECHNICAL 15 "Flames sliding in the smoothing").
    // Unmatched instead: placed by the camera's motion, it shows or goes
    // as in the game's own frames
    static const float slide = [] { const char* e = getenv("M3_SMOOTH_SLIDE"); return e ? float(atof(e)) : 12.0f; }();   // world units in a frame (cars, smoke: under 9; MEDIUM's flames 32-60)
    static const bool print_slide = getenv("M3_PRINT_SMOOTH_FAR") != nullptr;
    size_t unpaired = 0;
    for (size_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        if (match[i] < 0 || c.viewport >= cur.viewports.size() || vp_back[c.viewport] < 0) continue;
        float k[4][3], pred[4][3];
        std::memcpy(k, back[size_t(vp_back[c.viewport])].data(), sizeof k);
        affine_mul(c.m, k, pred);
        const float* a = prev.instances[size_t(match[i])].m[3];
        const float e = std::sqrt((a[0] - pred[3][0]) * (a[0] - pred[3][0]) + (a[1] - pred[3][1]) * (a[1] - pred[3][1]) + (a[2] - pred[3][2]) * (a[2] - pred[3][2]));
        if (print_slide && e > 1.0f) fprintf(stderr, "smooth slide: key %llx %.1f in the world%s, vp %u at %.0f %.0f %.0f, %u+%u vertices\n", (unsigned long long)c.key, e, e > slide ? " (unpaired)" : "", c.viewport, c.m[3][0], c.m[3][1], c.m[3][2], c.opaque_count, c.alpha_count);
        if (e > slide) { match[i] = -1; spin[i] = 0; unpaired++; }
    }
    if (print_smooth && unpaired) fprintf(stderr, "smooth: %zu pairs moved too far in the world (unpaired)\n", unpaired);
    static const int print_vp = getenv("M3_PRINT_SMOOTH_VP") ? atoi(getenv("M3_PRINT_SMOOTH_VP")) : -1;   // debug: one viewport's instances
    if (print_vp >= 0)
        for (size_t i = 0; i < cur.instances.size(); i++) {
            const SceneInstance& c = cur.instances[i];
            if (int(c.viewport) != print_vp) continue;
            fprintf(stderr, "smooth vp %d: key %llx at %.2f %.2f %.2f %s%s, vp back %s\n", print_vp, (unsigned long long)c.key, c.m[3][0], c.m[3][1], c.m[3][2],
                    match[i] < 0 ? "unmatched" : "matched", spin[i] ? " (turned: place only)" : "", vp_back[c.viewport] >= 0 ? "yes" : "no");
        }
    size_t placed = 0;
    out.viewports = cur.viewports;
    out.instances = cur.instances;
    out.opaque = cur.opaque;
    out.alpha = cur.alpha;
    out.point_lights = cur.point_lights;   // (the frame's own: they do not move with the smoothing)
    out.models = cur.models; out.polygons = cur.polygons; out.nodes = cur.nodes;
    out.sky_x = cur.sky_x;
    out.mirror = cur.mirror;
    static const bool no_place = getenv("M3_SMOOTH_NO_PLACE") != nullptr;
    for (size_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        if (c.viewport >= cur.viewports.size()) continue;
        if (vp_jumped[c.viewport] * 2 > vp_matched[c.viewport]) continue;   // the camera cut: as cur
        float pm[4][3];
        if (match[i] >= 0) std::memcpy(pm, prev.instances[size_t(match[i])].m, sizeof pm);
        else if (vp_back[c.viewport] >= 0 && !no_place) {   // new or jumped (debug: M3_SMOOTH_NO_PLACE draws them as cur): where the camera's motion puts it
            float k[4][3];
            std::memcpy(k, back[size_t(vp_back[c.viewport])].data(), sizeof k);
            affine_mul(c.m, k, pm);
            placed++;
        } else continue;
        float mt[4][3], inv[4][3], d[4][3];
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 3; b++) mt[a][b] = (a < 3 && spin[i]) ? c.m[a][b] : pm[a][b] + (c.m[a][b] - pm[a][b]) * t;
        if (!affine_inverse(c.m, inv)) continue;
        affine_mul(inv, mt, d);
        auto move = [&](std::vector<SceneVertex>& v, uint32_t first_v, uint32_t n) {
            for (uint32_t k = first_v; k < first_v + n; k++) {
                float* q = v[k].pos;
                const float x = q[0], y = q[1], z = q[2];
                q[0] = x * d[0][0] + y * d[1][0] + z * d[2][0] + d[3][0];
                q[1] = x * d[0][1] + y * d[1][1] + z * d[2][1] + d[3][1];
                q[2] = x * d[0][2] + y * d[1][2] + z * d[2][2] + d[3][2];
                float* nn = v[k].normal;   // (the shader makes it unit again)
                const float a = nn[0], b = nn[1], e = nn[2];
                nn[0] = a * d[0][0] + b * d[1][0] + e * d[2][0];
                nn[1] = a * d[0][1] + b * d[1][1] + e * d[2][1];
                nn[2] = a * d[0][2] + b * d[1][2] + e * d[2][2];
            }
        };
        move(out.opaque, c.first_opaque, c.opaque_count);
        move(out.alpha, c.first_alpha, c.alpha_count);
    }
    if (print_smooth)   // debug
        fprintf(stderr, "smooth: %zu new or jumped placed by their viewport's camera motion; %.3f ms in all\n", placed,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - between_t0).count());
    return true;
}

} // namespace m3
