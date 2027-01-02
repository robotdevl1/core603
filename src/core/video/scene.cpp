// Real3D scene walk (see scene.h). Row-vector convention: p = v * M.
#include <chrono>
#include "scene.h"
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

// pictures built (Scene::build): a game's count (SceneExtras::begin)
namespace {
uint32_t pictures_built = 0;
constexpr float AI_GLASS_TEXELS = 70.0f;   // the AI cars' glass: texels a model unit (TECHNICAL 5 "The AI cars' windows")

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
    bool past_white = false;     // SceneExtras::light_past_white, this walk
    bool plain_glass = false;    // SceneExtras::plain_glass, this walk
    float lod_scale = 0;         // the viewport's texture level scale (node word 3; TECHNICAL 5x)
    std::vector<FogViewport> fog_vps;   // every viewport's fog, for the scroll fog
    SceneViewport cur_vp{};      // the viewport being walked (its fog, for Scene::record)
    SceneViewport* live_vp = nullptr;   // the same, being filled (a substitute's lighting put in by draw_substitute)
    uint32_t vp_addr = 0, vp_pri = 0, node_addr = 0;   // for the instances' keys
    int dump_polys = 0;
    bool in_static = false;      // below a node in culling RAM (stage 9)
    uint32_t top_node = 0;       // the viewport's first node (stage 9 study)
    uint32_t path[64] = {};      // the nodes walked down to here, by depth (debug M3_PRINT_PATH)
    const Real3D* own_rp = nullptr;   // the frame's own memories (rp differs inside the dome)
    // the game's extras (scene_extras.h): nodes replaced by its substitute, drawn once a walk
    const SceneExtras* extras = nullptr;
    uint32_t extras_state = 0;   // theirs (SceneExtras::NodeAsk::state)
    bool sub_done = false;
    SceneExtras::Substitute sub;
    int inject_depth = -1;       // the depth of a substitute's nodes: their siblings are not followed
    SectionRecord* rec = nullptr;     // Scene::record: sections only, no polygons
    // recording: each viewport's lighting where its first section was met, and
    // how many sections it holds; the commonest viewport's is kept (Scud's first
    // viewport is a see-through layer with a sun of its own, TECHNICAL 15)
    struct RecLight { uint32_t vp; float light[11]; Mat coord; size_t count; };
    std::vector<RecLight> rec_lights;
    bool obj_origin = false;          // recording: this node's origin goes to rec->obj_at
    void draw_substitute();
    uint64_t key_salt = 0;       // XORed into the models' keys (SceneDraw::draw: a game's own drawn at a node)
    void car_node(uint32_t addr, const uint32_t* node, int off, uint32_t mat_index, SceneExtras::CarNode& cn) const;
    // the game's light for this viewport (SceneExtras::viewport_light; Daytona's
    // light along the track on a Scud pack, TECHNICAL 5d): lit, its cars take
    // the game's scales (car_light): the sun's light x probe_sun, the ambient
    // x probe_amb; probe_self scales the frame's own self-lit see-through
    // polygons (smoke, spray)
    bool vp_lit = false;
    float probe_sun = 1.0f, probe_amb = 1.0f;
    float model_scale = 1.0f;   // the scale the nodes give for their models' normals (word 1, bit 0)
    float probe_self = 1.0f;
    // a lit viewport's point lights (SceneExtras::lights; Scud's flames, TECHNICAL
    // 5d "Flame light"), asked once a viewport at the first world -> view
    // matrix met (the course's camera or a car's parent)
    bool vp_lights_done = false;
    // baked light on the scenery (lighting 2b, TECHNICAL 5d "Baked light on
    // the scenery"): polygons counted alike when baking and drawing, so each
    // finds its own values. bake_polys: 16 floats a polygon (4 world places,
    // the face normal, vertices); inst_light: the instance's, 4 slots of (sun,
    // sky) bytes a polygon, made scales by inst_scales (Substitute::scales)
    std::vector<float>* bake_polys = nullptr;
    const uint8_t* inst_light = nullptr;
    const float* inst_scales = nullptr;
    uint32_t inst_polys = 0, poly_n = 0;
    uint32_t vp_light_first = 0, vp_light_count = 0;   // this viewport's lights (set by add_lights)
    std::vector<float> light_ways;   // 3 floats a point light: a headlight's way (spot_way), else 0
    Mat last_wv{};                                     // the last list's camera: viewports with the same share it
    uint32_t last_first = 0, last_count = 0;
    bool have_last = false;
    void add_lights(const Mat& world_to_view);
    int vp_index = 0;            // viewports with polygons so far (M3_ONLY_VP)
    bool no_cull = getenv("M3_NO_CULL") != nullptr; // debug: draw back faces too
    bool keep_hidden = false;    // back faces into Scene::hidden
    bool full_light = getenv("M3_FULL_LIGHT") != nullptr; // debug: every polygon at full light
    const bool tint_all = scene_tint_all;   // read once a walk (scene.h)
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
    const uint32_t* lod = nullptr;   // the table of 4 detail levels the model asked for comes from
    void model_polys(uint32_t addr, const Mat& mv);
    void block(uint32_t addr);
    void link(uint32_t link);
    void list(uint32_t addr);
    void viewport(int pri, uint32_t addr, int depth);
};

// a matrix of 12 floats (rows 0-3, columns 0-2; scene_extras.h)
Mat rows12(const float* r) {
    Mat m = identity();
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 3; j++) m.m[i][j] = r[i * 3 + j];
    return m;
}

// the walk as a game's hooks see it (scene_extras.h)
struct WalkDraw final : SceneDraw {
    Walker& w;
    explicit WalkDraw(Walker& walker) : w(walker) {}
    Mat4 top() const override { return w.stack[w.sp].m; }
    void top_view(float t[3]) const override {
        const Mat v = mul(w.stack[w.sp], w.coord);
        for (int j = 0; j < 3; j++) t[j] = v.m[3][j];
    }
    Mat4 coord() const override { return w.coord.m; }
    Scene& scene() override { return w.s; }
    int room() const override { return 60 - w.sp; }
    void push(const float* rel12, const float (*base)[4]) override {
        Mat b;
        if (base) memcpy(b.m, base, sizeof b.m);
        else b = w.stack[w.sp];
        w.sp++;
        w.stack[w.sp] = rel12 ? mul(rows12(rel12), b) : b;
    }
    void pop() override { w.sp--; }
    void draw(const Real3D* mem, uint32_t node, const float* rel12, uint64_t salt, bool alone) override {
        const Real3D* own = w.rp;
        const int save_inject = w.inject_depth;
        const uint64_t save_salt = w.key_salt;
        w.rp = mem ? mem : w.own_rp;
        if (alone) w.inject_depth = w.node_depth + 1;
        w.key_salt = salt;
        w.sp++;
        w.stack[w.sp] = rel12 ? mul(rows12(rel12), w.stack[w.sp - 1]) : w.stack[w.sp - 1];
        w.block(node);
        w.sp--;
        w.key_salt = save_salt;
        w.inject_depth = save_inject;
        w.rp = own;
    }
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
        if (a == 0 || (a >> 24) > 1) break;
    }
    static const bool print_lists = getenv("M3_PRINT_PATH") != nullptr;   // debug: lists' entries
    if (print_lists) { fprintf(stderr, "list %06x:", addr); for (int i = 0; i < n; i++) fprintf(stderr, " %08x", *mem(addr + i, 1)); fprintf(stderr, "\n"); }
    while (n > 0) {
        const uint32_t e = *mem(addr + --n, 1), a = e & 0xffffff;
        if (e & 0x01000000) continue;   // an empty slot, whatever its address (Daytona 2 ends lists with 0x03080000; core TECHNICAL 5 "List entries with bit 24")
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
    const bool left_out = !sub.hide.empty() && rp == sub.mem && rp != own_rp && std::binary_search(sub.hide.begin(), sub.hide.end(), addr);   // (the game's: Substitute::hide)
    if ((node[0] & 0x300) == 0x300 || left_out) { // both bits: the node is not drawn (its sibling still is)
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
    if (addr == s.map_node && addr && live_vp && rp == own_rp) live_vp->course_map = true;   // (a mirrored race flips it about its own middle)
    if (!(addr & 0x800000) && !in_static && extras && rp == own_rp) {
        // the game's extras: this node walked, replaced by the walk's
        // substitute (the dome: PE's BEGINNER sections and then its fences,
        // not in the cars' viewports) or swapped (a Scud course's HUD map
        // walked in its memories under PE's map matrix)
        SceneExtras::NodeAsk ask;
        ask.addr = addr;
        ask.top = top_node;
        ask.state = &extras_state;
        const SceneExtras::At at = extras->at_node(ask);
        if (at == SceneExtras::At::Swap) {
            node_depth--;
            const int save_inject = inject_depth;
            rp = ask.mem;
            inject_depth = node_depth + 1;
            block(ask.node);
            inject_depth = save_inject;
            rp = own_rp;
            if ((node[0] & 7) != 6) link(node[8 - off]);
            return;
        }
        if (at == SceneExtras::At::Replace) {
            node_depth--;
            if (!sub_done) draw_substitute();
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
    const float save_psun = probe_sun, save_pamb = probe_amb, save_scale = model_scale;
    if (off == 0 && (node[1] & 1)) model_scale = f32(node[1] & ~3u);
    // a car's node (display list, depth 2; scene_extras.h): the game's
    // hooks may leave it out (SB's toys in place of Daytona's cars) or draw
    // after it (the player's car shadow)
    SceneExtras::CarNode cn;
    const bool car = extras && rp == own_rp && !rec && (addr & 0x800000) && node_depth == 2;
    if (car) {
        car_node(addr, node, off, mat_index, cn);
        if (vp_lit && cn.placed) {
            // a car at its world place: the game's light there (its point lights first)
            if (!vp_lights_done) add_lights(mul(stack[sp - 1], coord));
            float sun, amb;
            if (extras->car_light(cn, sun, amb)) { probe_sun = sun; probe_amb = amb; }
        }
        WalkDraw d{*this};
        if (extras->at_car_node(cn, d) == SceneExtras::Car::Hide) {
            sp--;
            tex_off_x = save_ox; tex_off_y = save_oy; tex_off_page = save_op;
            in_static = was_static;
            probe_sun = save_psun; probe_amb = save_pamb; model_scale = save_scale;
            const bool sibling = (node[0] & 7) != 6 && node_depth != inject_depth;
            node_depth--;
            if (sibling) link(node[8 - off]);
            return;
        }
    }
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
        if (l && (child & 0x1000000)) {
            lod = l;
            model(l[0] & 0xffffff);
            lod = nullptr;
        }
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
    if (car) {
        tex_off_x = save_ox; tex_off_y = save_oy; tex_off_page = save_op;
        in_static = was_static;
        WalkDraw d{*this};
        extras->after_car_node(cn, uint32_t(s.opaque.size() + s.alpha.size() - verts_before), d);
    }
    sp--;
    tex_off_x = save_ox; tex_off_y = save_oy; tex_off_page = save_op;
    in_static = was_static;
    probe_sun = save_psun; probe_amb = save_pamb; model_scale = save_scale;
    // the sibling is at this node's depth (a long chain of siblings is not
    // nesting: counted as such, BotE's course chains passed the limit and
    // its water was cut, TECHNICAL 12)
    const bool sibling = (node[0] & 7) != 6 && node_depth != inject_depth;
    node_depth--;
    if (sibling) link(node[8 - off]);
}

// the game's substitute for this camera (the dome: BotE's sections in place
// of PE's course), walked in its memories once a walk (the textures of what
// they draw on pages 2-3)
void Walker::draw_substitute() {
    sub_done = true;
    float cam[3];
    camera_pos(stack[sp], cam);
    sub.mem = nullptr;
    sub.items.clear();
    sub.light = nullptr;
    sub.scales = nullptr;
    extras->substitute(s, cam, stack[sp].m, sub);
    if (const float* l = sub.light) {
        // the lighting the game gives this place (a Scud course: the recorded
        // game's sun, ambient and fog) for the rest of this viewport
        Mat cv = mul(stack[sp], coord);
        sun_to(l, cv, light);
        light_intensity = l[3]; ambient = l[4];
        if (live_vp) {
            for (int j = 0; j < 3; j++) { live_vp->sun[j] = light[j]; live_vp->fog[j] = l[5 + j]; }
            live_vp->sun_intensity = l[3]; live_vp->ambient = l[4];
            live_vp->fog_density = l[8]; live_vp->fog_start = l[9]; live_vp->fog_ambient = l[10];
        }
    }
    if (!sub.mem) return;
    const Real3D* own = rp;
    const int save_inject = inject_depth;
    rp = sub.mem;
    inject_depth = node_depth + 1;
    const float save_ps = probe_sun, save_pa = probe_amb;
    if (vp_lit && !vp_lights_done) add_lights(mul(stack[sp], coord));
    if (sp < 60) {
        sp++;
        for (const SceneExtras::Item& it : sub.items) {
            // the node where the game puts it: its matrix relative to the camera, then the camera
            Mat rel = identity();
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) rel.m[r][c] = it.m[r * 3 + c];
            stack[sp] = mul(rel, stack[sp - 1]);
            inst_light = it.light && sub.scales ? it.light : nullptr;
            inst_scales = sub.scales;
            if (inst_light) { inst_polys = it.light_polys; poly_n = 0; }
            block(it.node);
        }
        inst_light = nullptr;
        sp--;
    }
    probe_sun = save_ps; probe_amb = save_pa;
    inject_depth = save_inject;
    rp = own;
}

void Walker::add_lights(const Mat& wv) {
    vp_lights_done = true;
    if (have_last && !memcmp(&last_wv, &wv, sizeof wv)) { vp_light_first = last_first; vp_light_count = last_count; return; }
    vp_light_first = uint32_t(s.point_lights.size() / 8);
    extras->lights(wv.m, int(vp_pri), s.point_lights);
    s.point_lights.resize(s.point_lights.size() / 8 * 8);
    vp_light_count = uint32_t(s.point_lights.size() / 8) - vp_light_first;
    light_ways.resize(size_t(vp_light_first + vp_light_count) * 3);
    for (size_t i = vp_light_first; i < size_t(vp_light_first) + vp_light_count; i++) spot_unpack(s.point_lights[i * 8 + 7], &light_ways[i * 3]);
    last_wv = wv; last_first = vp_light_first; last_count = vp_light_count; have_last = true;
}

// a car node's words for the game's hooks (scene_extras.h)
void Walker::car_node(uint32_t addr, const uint32_t* node, int off, uint32_t mat_index, SceneExtras::CarNode& cn) const {
    cn.addr = addr;
    cn.flags = node[0];
    cn.child = node[7 - off];
    cn.matrix = mat_index;
    cn.top = top_node;
    Mat own = identity();
    if (node[0] & 0x10) { own.m[3][0] = f32(node[4 - off]); own.m[3][1] = f32(node[5 - off]); own.m[3][2] = f32(node[6 - off]); cn.placed = cn.moved_only = true; }
    else if (mat_index) cn.placed = load_matrix(mat_index, own);
    memcpy(cn.own, own.m, sizeof own.m);
    memcpy(cn.parent, stack[sp - 1].m, sizeof cn.parent);
    cn.vrom = rp->vrom;
}

void Walker::model(uint32_t addr) {
    if (rec) return;
    const Mat mv = mul(stack[sp], coord);
    SceneInstance in{};
    in.first_opaque = uint32_t(s.opaque.size());
    in.first_alpha = uint32_t(s.alpha.size());
    in.first_hidden = uint32_t(s.hidden.size());
    model_polys(addr, mv);
    in.hidden_count = uint32_t(s.hidden.size()) - in.first_hidden;
    in.opaque_count = uint32_t(s.opaque.size()) - in.first_opaque;
    in.alpha_count = uint32_t(s.alpha.size()) - in.first_alpha;
    if (!in.opaque_count && !in.alpha_count && !in.hidden_count) return;
    uint64_t k = (uint64_t(node_addr & 0xffffff) << 32) | (addr & 0xffffffffu);
    k ^= (uint64_t(vp_addr) * 4 + vp_pri) * 0x9E3779B97F4A7C15ull;
    if (rp != own_rp) k ^= 0xD0E0000000000000ull;   // the dome's models: other memories
    k ^= key_salt;   // a game's own drawn at a node (SceneDraw::draw: SB's toys, each its car's)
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
    auto vertex = [fixed](const uint32_t* p, V& v) {
        v.x = float(int32_t(p[0]) >> 8) * fixed;
        v.y = float(int32_t(p[1]) >> 8) * fixed;
        v.z = float(int32_t(p[2]) >> 8) * fixed;
        v.u = float(uint16_t(p[3] >> 16));
        v.v = float(uint16_t(p[3]));
        v.nx = float(int8_t(p[0])) / 127.0f;
        v.ny = float(int8_t(p[1])) / 127.0f;
        v.nz = float(int8_t(p[2])) / 127.0f;
        v.xb = uint8_t(p[0]);       // fixed shading: the light value
    };
    // A model may start with vertices of the polygon stored before it: the
    // last one of its own lower detail level, which ends where it starts
    // (Get Bass: two of the six pieces of a bass's body). prev is set from
    // there; false: no such level (a bad address)
    auto before = [&]() {
        if (!lod || addr < 0x100000) return false;
        for (int e = 1; e < 4; e++) {
            const uint32_t from = lod[e] & 0xffffff;
            if (from < 0x100000 || from >= addr || addr - from > 0x10000) continue;
            const uint32_t *p = rp->vrom + from, *end = base;
            V c[4] = {};
            for (bool start = true; end - p >= 7; start = false) {
                const uint32_t* h = p;
                if (h[6] == 0 || (start && (h[0] & 0x0f))) break;
                p += 7;
                V n[4];
                int k = 0;
                for (int v = 0; v < 4; v++) if (h[0] & (1u << v)) n[k++] = c[v];
                const int nv = (h[0] & 0x40) ? 4 : 3;
                if (end - p < 4 * (nv - k)) break;
                for (; k < nv; k++, p += 4) vertex(p, n[k]);
                std::copy(n, n + nv, c);
                if (!(h[1] & 4)) continue;
                if (p != end) break;
                std::copy(c, c + 4, prev);
                return true;
            }
        }
        return false;
    };
    for (int guard = 0; guard < 100000; guard++) {
        if (i + 7 > limit) return;
        const uint32_t* h = base + i;
        i += 7;
        if (first && (h[0] & 0x0f) && !before()) return;
        first = false;
        if (h[6] == 0) return;
        bool last = h[1] & 4;
        int nv = (h[0] & 0x40) ? 4 : 3;
        float uvscale = (h[1] & 0x40) ? 1.0f : 1.0f / 8.0f;
        int k = 0;
        for (int v = 0; v < 4; v++) if (h[0] & (1 << v)) cur[k++] = prev[v];
        for (; k < nv; k++) {
            if (i + 4 > limit) return;
            vertex(base + i, cur[k]);
            i += 4;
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
        // word 4 bit 7 ("translator map"): the colour counts in sixteenths, 0x10 the
        // texture as it is (Supermodel's reading, read only; TECHNICAL 5 "The
        // translator map's colours"). Past 0x10 it would brighten: held at white here
        if (h[4] & 0x80) {
            uint32_t c16 = 0;
            for (int sh = 0; sh < 24; sh += 8) c16 |= std::min<uint32_t>(255, ((color >> sh) & 0xff) * 16) << sh;
            color = c16;
        }
        for (const auto& [model, c] : s.recolour)
            if (addr == model && rp == own_rp) color = c;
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
            // a microtexture (word 2 bits 2-7: least level, on, number; TECHNICAL 5x)
            static const bool micro_on = !getenv("M3_MICROTEXTURE") || atoi(getenv("M3_MICROTEXTURE")) != 0;
            if (micro_on && (h[2] & 0x10)) tex0 |= MICRO | (((h[2] >> 5) & 7) << 25) | (((h[2] >> 2) & 3) << 28);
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
        // (its test is one bit: a road in format 7, no texel wholly solid, was cut away
        // whole; TECHNICAL 5 "Contour and the graded format")
        const bool graded = rp->graded_contour && (h[6] & 0x400) && ((h[6] >> 7) & 7) == 7;
        if ((h[6] & 0x80000000u) && !graded) flags |= 8;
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
        if (ai_glass_on && !plain_glass && rp == own_rp && rp->step >= 0x20 && !(h[6] & 0x400) && !opaque && trans == 26 && rgb == 0x997f7f) {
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
        // the player's own glass (the same texture, see above) from inside the car: a third as
        // strong, and no highlight of the sun (it made the glass solid white, whatever its alpha).
        // Inside: the eye within the box the car's windows make (x +-0.75, y 0.94 to 1.23, z -0.92
        // to 1.73), one answer for all of them (by each pane's distance, a chase view's nearest panes went plain alone)
        if (plain_glass && rp == own_rp && rp->step >= 0x20 && !opaque && (tex0 & 0x3fffff) == 0x109014) {
            // the eye's place in the car (mv is rigid, up to a scale)
            float eye[3];
            for (int j = 0; j < 3; j++) {
                float d = 0, n = 0;
                for (int k = 0; k < 3; k++) { d -= mv.m[3][k] * mv.m[j][k]; n += mv.m[j][k] * mv.m[j][k]; }
                eye[j] = n > 0 ? d / n : 1e9f;
            }
            const bool inside = std::fabs(eye[0]) < 0.9f && eye[1] > 0 && eye[1] < 1.4f && eye[2] > -1.0f && eye[2] < 1.8f;
            if (inside) {
                alpha8 /= 3;
                flags &= ~(1u << 15);
            }
        }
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
            if (!(h[1] & 0x10)) {
                if (keep_hidden && !alpha)
                    for (int v = 2; v < nv; v++)
                        for (int k : {0, v - 1, v}) {
                            SceneVertex o{};
                            std::copy(pv[k], pv[k] + 3, o.pos);
                            s.hidden.push_back(o);
                        }
                if (last) return;
                continue;
            }
            side = -1.0f;
        }
        const bool smooth = h[1] & 0x08, fixed_shade = (h[1] & 0x20) && !smooth;
        if (!(h[6] & 0x10000) && !full_light && !fixed_shade) flags |= 1u << 24;
        // Step 1.5+ light (TECHNICAL 5d "Step 1.5+ light"): the light is not
        // capped at 1 (Step 1.0 boards cap it), and on Step 1.5 polygons
        // without lighting are brightened. On for Step 1.5 memories (Scud and
        // its packs); M3_SM_LIGHT=0 off, =2 every Step 2.x too; a Step 2.x game
        // that wants it sets Real3D::light_past_white, or SceneExtras::light_past_white
        // for every memory of the walk
        static const int sm_mode = getenv("M3_SM_LIGHT") ? atoi(getenv("M3_SM_LIGHT")) : 1;
        const bool uncapped = sm_mode >= 1 && (rp->step == 0x15 || ((sm_mode >= 2 || rp->light_past_white || past_white) && rp->step > 0x15));
        if (uncapped) flags |= 1u << 27;
        if (smooth) flags |= 1u << 25;
        if (!(h[6] & 0x10000) && !full_light) flags |= 1u << 28;
        // the viewport's point lights within reach of this polygon (its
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
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= reach * reach) continue;
                if (l[7] > 0) {   // a headlight: all of it outside the cone (35 degrees, model.frag's)?
                    const float* w = &light_ways[size_t(vp_light_first + k) * 3];
                    const float ahead = -(dx * w[0] + dy * w[1] + dz * w[2]), aside = std::sqrt(std::max(0.0f, d2 - ahead * ahead));
                    if (aside * 0.82f - ahead * 0.573f > r) continue;
                }
                lmask |= 1u << k;
            }
        }
        // the texture's level at distance w is log2(w * w / lod): the polygon's plane's
        // distance from the eye, its texel density (header word 5's top 24 bits, 10.14;
        // 12.12 before Step 1.5) and the viewport's scale (TECHNICAL 5x)
        float lod = 0;
        if (flags & 1) lod = std::fabs(fn[0] * pv[0][0] + fn[1] * pv[0][1] + fn[2] * pv[0][2]) * lod_scale * float(h[5] >> 8) / (rp->step >= 0x15 ? 16384.0f : 4096.0f);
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
            if (rp->shrunk_normals && !fixed_shade && len > 0) {   // TECHNICAL 5 "A shrunk model's light"
                const float hx = float(int32_t(h[1]) >> 8) * n22, hy = float(int32_t(h[2]) >> 8) * n22, hz = float(int32_t(h[3]) >> 8) * n22;
                const float raw = smooth ? std::sqrt(c.nx * c.nx + c.ny * c.ny + c.nz * c.nz) : std::sqrt(hx * hx + hy * hy + hz * hz);
                const float k = len / (raw * std::fabs(model_scale));
                if (k < 0.99f) vs *= k;   // (a grown one's is capped at the full sun)
            }
            if (inst_light && pidx < inst_polys) {
                const uint8_t* q = inst_light + (size_t(pidx) * 4 + v) * 2;
                vs = inst_scales[q[0]]; va = inst_scales[256 + q[1]];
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
            o.lod = lod;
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
    // (cars are walked in viewports of their own, not the course's: any below the HUD's level)
    SceneExtras::ViewportLight vl;
    if (extras) extras->viewport_light(pri, vl);
    vp_lit = vl.lit;
    probe_self = vl.self;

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
    // "Off-centre frustums"). Top and bottom likewise (word 10 = top / (top +
    // bottom)): equal in most games, 0.8 where the horizon is set low.
    float l = f32(node[12]) / f32(node[13]), rr = f32(node[16]) / -f32(node[17]);
    float t = f32(node[14]) / f32(node[15]), b = f32(node[18]) / -f32(node[19]);
    if (!(l + rr > 1e-6f) || !std::isfinite(l + rr)) l = rr = 1.0f;
    if (!(t + b > 1e-6f) || !std::isfinite(t + b)) t = b = 1.0f;
    // the shader takes x * sx / 2 (sx = 2 / tangent: clip x = x / tangent)
    v.sx = 4.0f / (l + rr);
    v.sy = 4.0f / (t + b);
    v.cx = (l - rr) / (l + rr);
    v.cy = (t - b) / (t + b);
    if (getenv("M3_PRINT_FRUSTUM"))   // debug
        fprintf(stderr, "frustum pri %d %gx%g at %g,%g: tangents l %g r %g t %g b %g; w8-11 %g %g %g %g\n", pri, v.w, v.h, v.x, v.y, l, rr, t, b,
                f32(node[8]), f32(node[9]), f32(node[10]), f32(node[11]));
    matrix_base = node[22];
    lod_scale = std::fabs(f32(node[3]));
    if (!std::isfinite(lod_scale)) lod_scale = 0;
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
        v.fog_spot = no_spot ? 0 : (node[0x20] >> 8) & 7;
        v.fog_spot_level = float((node[0x24] >> 16) & 0xff) / 255.0f;
        if (!std::isfinite(v.spot_start) || !std::isfinite(v.spot_extent)) { v.spot_rgb[0] = v.spot_rgb[1] = v.spot_rgb[2] = 0; v.fog_spot = 0; }
    }
    fog_vps.push_back({v, float(node[0x20] & 0xff) / 255.0f, float(node[0x24] & 0xff) / 255.0f});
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
    // the game may move the eye (SB's special cars: Scud's chase camera)
    if (extras) {
        float eye[3] = {coord.m[3][0], coord.m[3][1], coord.m[3][2]};
        extras->viewport_begin(pri, eye);
        for (int j = 0; j < 3; j++) coord.m[3][j] = eye[j];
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
    link(node[2]);
    if (extras) {   // (as at a car's node: SB's toys the game left out this picture)
        const int save_depth = node_depth;
        node_depth = 2;
        WalkDraw d{*this};
        extras->viewport_end(d);
        node_depth = save_depth;
    }
    live_vp = nullptr;
    v.opaque_count = uint32_t(s.opaque.size()) - v.first_opaque;
    v.first_light = vp_light_first; v.light_count = vp_light_count;
    v.alpha_count = uint32_t(s.alpha.size()) - v.first_alpha;
    bool keep = true;
    if (const char* only = getenv("M3_ONLY_VP")) keep = atoi(only) == vp_index; // debug: one viewport alone
    if (const char* h = getenv("M3_HUD_FROM")) keep = keep && v.priority < atoi(h);   // debug: viewports of this priority and up left out (ArcadeLook::title_hud)
    if (v.opaque_count || v.alpha_count) vp_index++;
    if (!keep) { s.opaque.resize(v.first_opaque); s.alpha.resize(v.first_alpha); s.instances.resize(first_instance); return; }
    if (v.opaque_count || v.alpha_count) s.viewports.push_back(v);
    else s.instances.resize(first_instance);   // (models all turned away)
}
}

bool scene_tint_all = true;
void walk_node(const Real3D& mem, uint32_t node, const float* m12, Scene& s, std::vector<float>* bake) {
    s.opaque.clear(); s.alpha.clear(); s.hidden.clear(); s.instances.clear(); s.nodes = 0;
    Walker w{&mem, s};
    w.own_rp = nullptr;          // all of it the node's memories'
    w.no_cull = true;            // both sides of every polygon
    w.full_light = false;
    w.coord = identity();
    w.bake_polys = bake;
    w.sp = 1;
    w.stack[0] = identity();
    Mat rel = identity();
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++) rel.m[r][c] = m12[r * 3 + c];
    w.stack[1] = rel;
    w.node_depth = 0;
    w.inject_depth = 1;
    w.block(node);
}

void Scene::build(const Real3D& r, int dump) {
    pictures_built++;
    backdrop = 0;
    if (extras) extras->begin(pictures_built);
    opaque.clear();
    alpha.clear();
    hidden.clear();
    viewports.clear();
    instances.clear();
    point_lights.clear();
    water.on = false;
    shadow.on = false;
    shadow.level = 0;
    reflections = false;
    reflect_sky = Sky{};
    wet = SceneWet{};
    models = polygons = nodes = 0;
    unit = r.units_per_metre;
    Walker w{&r, *this};
    w.own_rp = &r;
    w.extras = extras.get();
    w.keep_hidden = extras && extras->keep_hidden();
    w.past_white = extras && extras->light_past_white();
    w.plain_glass = extras && extras->plain_glass();
    w.dump_polys = dump;
    for (int pri = 0; pri < 4; pri++) w.viewport(pri, 0x800000, 0);
    scroll_fog = scroll_fog_of(w.fog_vps);
    if (extras) extras->built(*this);
}

void spot_unpack(float packed, float w[3]) {
    w[0] = w[1] = w[2] = 0;
    if (packed <= 0) return;
    float x = std::fmod(packed - 1, 4096.0f) / 2047.5f - 1, y = std::floor((packed - 1) / 4096.0f) / 2047.5f - 1;
    const float z = 1 - std::fabs(x) - std::fabs(y);
    if (z < 0) {
        const float a = (1 - std::fabs(y)) * (x < 0 ? -1.0f : 1.0f), b = (1 - std::fabs(x)) * (y < 0 ? -1.0f : 1.0f);
        x = a; y = b;
    }
    const float l = std::sqrt(x * x + y * y + z * z);
    w[0] = x / l; w[1] = y / l; w[2] = z / l;
}

float spot_way(const float w[3]) {
    const float l = std::max(std::fabs(w[0]) + std::fabs(w[1]) + std::fabs(w[2]), 1e-6f);
    float x = w[0] / l, y = w[1] / l;
    if (w[2] < 0) {
        const float a = (1 - std::fabs(y)) * (x < 0 ? -1.0f : 1.0f), b = (1 - std::fabs(x)) * (y < 0 ? -1.0f : 1.0f);
        x = a; y = b;
    }
    auto bits = [](float v) { return std::floor(std::clamp((v + 1) * 2047.5f + 0.5f, 0.0f, 4095.0f)); };
    return 1 + bits(x) + 4096 * bits(y);
}

void Scene::mark_caster(SceneInstance& in, bool takes) {
    in.caster = true;
    if (takes) return;
    for (uint32_t i = in.first_opaque; i < in.first_opaque + in.opaque_count; i++) opaque[i].flags |= SHADOW_CASTER;
    for (uint32_t i = in.first_alpha; i < in.first_alpha + in.alpha_count; i++) alpha[i].flags |= SHADOW_CASTER;
}

// Which viewport's scroll fog a picture shows, and whether it shows (what
// Supermodel's pictures do; docs/TECHNICAL 5 "Scroll fog"). The lowest
// priority that has any gives it, the thickest there. It needs a viewport of
// the same fog colour whose fog is on in some way: by depth, by scroll
// attenuation, or by a spotlight on fog; that one gives the brightness and
// the spotlight, which shows only where there is no depth fog.
ScrollFog scroll_fog_of(const std::vector<FogViewport>& vps) {
    const FogViewport* from = nullptr;
    for (const FogViewport& f : vps) {
        if (f.scroll <= 0) continue;
        if (!from || f.v.priority < from->v.priority || (f.v.priority == from->v.priority && f.scroll > from->scroll)) from = &f;
    }
    ScrollFog out;
    if (!from) return out;
    for (const FogViewport& f : vps) {
        if (!std::equal(f.v.fog, f.v.fog + 3, from->v.fog)) continue;
        const bool depth_fog = f.v.fog_density > 0 || f.v.fog_start > 0 || f.scroll_attenuation > 0;
        const bool spot = f.v.fog_spot && f.v.fog_spot_level > 0;
        if (!depth_fog && !spot) continue;
        out.alpha = from->scroll;
        out.x = from->v.x; out.y = from->v.y; out.w = from->v.w; out.h = from->v.h;
        out.spot_x = f.v.spot_x; out.spot_y = f.v.spot_y; out.spot_rx = f.v.spot_rx; out.spot_ry = f.v.spot_ry;
        for (int j = 0; j < 3; j++) {
            out.rgb[j] = from->v.fog[j] * f.v.fog_ambient;
            if (!depth_fog && (f.v.fog_spot & (4u >> j))) out.spot_rgb[j] = from->v.fog[j] * f.v.fog_spot_level;
        }
        break;
    }
    return out;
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
// what moves a thing drawn with c to where p would draw it: inverse(c) * p. A
// thing pressed flat (a shadow laid on the road: its three axes in one plane)
// has no inverse, and one made from the last digits threw it across the
// picture; all of it lies in that plane, so there the plane's normal stands in
// for the third axis (TECHNICAL 5b "Smoothing: a flattened shadow")
bool motion(const float (&c)[4][3], const float (&p)[4][3], float o[4][3]) {
    auto cross = [](const float* a, const float* b, float* n) {
        n[0] = a[1] * b[2] - a[2] * b[1]; n[1] = a[2] * b[0] - a[0] * b[2]; n[2] = a[0] * b[1] - a[1] * b[0];
    };
    auto len = [](const float* a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); };
    float n[3], inv[4][3];
    cross(c[1], c[2], n);
    const float det = c[0][0] * n[0] + c[0][1] * n[1] + c[0][2] * n[2];
    if (std::fabs(det) > 1e-3f * len(c[0]) * len(c[1]) * len(c[2])) {
        if (!affine_inverse(c, inv)) return false;
        affine_mul(inv, p, o);
        return true;
    }
    int out = -1;   // the axis left out: the other two span the plane best
    float most = 0;
    for (int k = 0; k < 3; k++) {
        cross(c[(k + 1) % 3], c[(k + 2) % 3], n);
        if (len(n) > most) { most = len(n); out = k; }
    }
    if (out < 0) return false;
    float cf[4][3], pf[4][3];
    std::memcpy(cf, c, sizeof cf);
    std::memcpy(pf, p, sizeof pf);
    cross(c[(out + 1) % 3], c[(out + 2) % 3], cf[out]);
    cross(p[(out + 1) % 3], p[(out + 2) % 3], pf[out]);
    const float lc = len(cf[out]), lp = len(pf[out]);
    if (!(lc > 1e-9f) || !(lp > 1e-9f)) return false;
    for (int j = 0; j < 3; j++) { cf[out][j] /= lc; pf[out][j] /= lp; }
    if (!affine_inverse(cf, inv)) return false;
    affine_mul(inv, pf, o);
    return true;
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

bool scene_between(const Scene& prev, const Scene& cur, float t, Scene& out, bool blur) {
    if (&prev == &cur || (t >= 1.0f && !blur) || cur.instances.empty() || prev.instances.empty()) return false;
    const auto between_t0 = std::chrono::steady_clock::now();
    t = std::clamp(t, 0.0f, 1.0f);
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
    thread_local std::vector<uint8_t> hold;   // cur instance: drawn as cur
    hold.assign(cur.instances.size(), 0);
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
            // the HUD's repeated pieces (a graph's line, each piece in the colour
            // of its age: the colours move along it, the pieces do not): no motion
            // to tell, drawn as they are (TECHNICAL 5b "Smoothing: a line of pieces")
            if (cur.instances[i].viewport < cur.viewports.size() && cur.viewports[cur.instances[i].viewport].priority == 3 && (n > 1 || count(pk, k) > 1)) {
                match[i] = -1; hold[i] = 1;
                continue;
            }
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
                float ud = 16.0f * cur.unit * cur.unit;
                for (uint32_t u : once) {
                    const float* q = cur.instances[u].m[3];
                    const float d = (q[0] - c.m[3][0]) * (q[0] - c.m[3][0]) + (q[1] - c.m[3][1]) * (q[1] - c.m[3][1]) + (q[2] - c.m[3][2]) * (q[2] - c.m[3][2]);
                    if (d < ud) { ud = d; u_best = int32_t(u); }
                }
                float k[4][3];
                if (u_best < 0 || !motion(cur.instances[size_t(u_best)].m, prev.instances[size_t(match[size_t(u_best)])].m, k)) { ok = false; break; }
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
    thread_local std::vector<std::pair<uint32_t, uint32_t>> leapt, near_kept;   // cur, prev instances: paired, but jumped
    leapt.clear(); near_kept.clear();
    for (size_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        if (match[i] < 0) continue;
        const SceneInstance& p = prev.instances[size_t(match[i])];
        matched++;
        vp_matched[c.viewport]++;
        const int jump = jumped(p.m, c.m);
        if (jump) vp_jumped[c.viewport]++;
        if (jump == 2) { leapt.push_back({uint32_t(i), uint32_t(match[i])}); match[i] = -1; if (print_smooth) { float d2 = c.m[3][0]*c.m[3][0]+c.m[3][1]*c.m[3][1]+c.m[3][2]*c.m[3][2]; fprintf(stderr, "smooth jump: vp %u key %llx dist %.1f\n", c.viewport, (unsigned long long)c.key, std::sqrt(d2)); } }
        else if (jump == 1) { spin[i] = 1; spun++; }
    }
    // a part of a car that sweeps close past the eye moves by more than the jump's
    // share of its distance, and was unpaired, though its car's body, larger and
    // further off, was not: the wheels stood off the car, or were left out of it.
    // Kept if the nearest thing that moved plainly says it was just there
    // (TECHNICAL 5b "Smoothing: a car close past the eye")
    static const bool no_near = getenv("M3_SMOOTH_NO_NEAR") != nullptr;   // debug: as before
    size_t kept_near = 0;
    if (!no_near)
        for (auto [i, j] : leapt) {
            const SceneInstance& c = cur.instances[i];
            int32_t by = -1;
            float bd = 16.0f * cur.unit * cur.unit;   // 4 m
            for (uint32_t u = 0; u < cur.instances.size(); u++) {
                if (match[u] < 0 || spin[u] || cur.viewports[cur.instances[u].viewport].priority != cur.viewports[c.viewport].priority) continue;
                const float* q = cur.instances[u].m[3];
                const float d = (q[0] - c.m[3][0]) * (q[0] - c.m[3][0]) + (q[1] - c.m[3][1]) * (q[1] - c.m[3][1]) + (q[2] - c.m[3][2]) * (q[2] - c.m[3][2]);
                if (d < bd) { bd = d; by = int32_t(u); }
            }
            float k[4][3], pred[4][3];
            if (by < 0 || !motion(cur.instances[size_t(by)].m, prev.instances[size_t(match[size_t(by)])].m, k)) continue;
            affine_mul(c.m, k, pred);
            const SceneInstance& p = prev.instances[j];
            if (std::hypot(p.m[3][0] - pred[3][0], p.m[3][1] - pred[3][1], p.m[3][2] - pred[3][2]) > 0.3f * cur.unit) continue;
            near_kept.push_back({i, j});
        }
    for (auto [i, j] : near_kept) {   // (after the search: a kept one is no witness for the next)
        const SceneInstance &c = cur.instances[i], &p = prev.instances[j];
        match[i] = int32_t(j);
        vp_jumped[c.viewport]--;
        float turned[4][3];
        std::memcpy(turned, p.m, sizeof turned);
        std::memcpy(turned[3], c.m[3], sizeof turned[3]);
        if (jumped(turned, c.m)) { spin[i] = 1; spun++; }
        kept_near++;
    }
    if (print_smooth) fprintf(stderr, "smooth: %zu of %zu jumps kept by the thing beside them\n", kept_near, leapt.size());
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
        float d[4][3];
        if (!motion(c.m, prev.instances[size_t(match[i])].m, d)) continue;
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
    static const float slide = [] { const char* e = getenv("M3_SMOOTH_SLIDE"); return e ? float(atof(e)) : 12.0f; }();   // metres in a frame (cars, smoke: under 9; MEDIUM's flames 32-60)
    static const bool print_slide = getenv("M3_PRINT_SMOOTH_FAR") != nullptr;
    // a viewport of moving things only (the cars') has no still scenery to
    // tell the camera's motion by: it borrows the fullest viewport's, if by
    // that at least half its pairs moved as far as things do. Unchecked, two
    // far cars of one model were paired with each other's place as one of
    // them left the game's list or came back, and one was drawn 7-33 units
    // off for a refresh (TECHNICAL 5b "Smoothing: far cars warped")
    static const bool no_borrow = getenv("M3_SMOOTH_NO_BORROW") != nullptr;   // debug: as before
    const float MOVER = 4.0f * cur.unit;   // metres in a frame: a car at 310 km/h 1.5
    thread_local std::vector<uint8_t> borrowed;
    borrowed.assign(cur.viewports.size(), 0);
    thread_local std::vector<uint8_t> steady;   // by its pairs, seen by the same eye as the fullest: no cut of its own
    steady.assign(cur.viewports.size(), 0);
    auto moved = [&](const SceneInstance& c, const SceneInstance& p, int32_t by) {
        float k[4][3], pred[4][3];
        std::memcpy(k, back[size_t(by)].data(), sizeof k);
        affine_mul(c.m, k, pred);
        return std::hypot(p.m[3][0] - pred[3][0], p.m[3][1] - pred[3][1], p.m[3][2] - pred[3][2]);
    };
    int32_t camera = -1;
    size_t fullest = 0;
    // the world is the first priority drawn: 0 in the racing games, 1 in Emergency Call Ambulance (TECHNICAL 5t); 3 is the HUD's
    int world = 3;
    for (size_t v = 0; v < cur.viewports.size(); v++)
        if (!vp_list[v].empty()) world = std::min(world, cur.viewports[v].priority);
    if (world == 3) world = 0;
    for (size_t v = 0; v < cur.viewports.size() && !no_borrow; v++)
        if (vp_back[v] >= 0 && cur.viewports[v].priority == world && vp_list[v].size() > fullest) { fullest = vp_list[v].size(); camera = vp_back[v]; }
    for (size_t v = 0; v < cur.viewports.size() && camera >= 0; v++) {
        if (v == cur.instances[size_t(camera)].viewport || cur.viewports[v].priority != world || vp_list[v].empty()) continue;
        size_t fits = 0;
        for (uint32_t i : vp_list[v]) fits += moved(cur.instances[i], prev.instances[size_t(match[i])], camera) < MOVER;
        if (fits * 2 < vp_list[v].size()) continue;
        steady[v] = 1;
        borrowed[v] = vp_back[v] < 0;
    }
    // most of a viewport's models jumping is a camera cut, but a spinning wheel
    // counts as a jump, and the rivals' viewport is mostly wheels: one that fits
    // the camera's motion was not cut (else, now and then, the rivals were drawn
    // unsmoothed for a frame; TECHNICAL 5b "Smoothing: the rivals' wheels taken for a cut")
    // The player's car too: its parts agree with each other, and with its tyres burning most of its
    // viewport is puffs of smoke and tyres that jump (TECHNICAL 5b "Smoothing: a burnout taken for a cut")
    static const bool no_steady = getenv("M3_SMOOTH_NO_STEADY") != nullptr;   // debug: as before
    auto was_cut = [&](uint32_t v) { return !(no_steady ? borrowed[v] : steady[v]) && vp_jumped[v] * 2 > vp_matched[v]; };
    if (print_smooth)
        for (size_t v = 0; v < cur.viewports.size(); v++)
            fprintf(stderr, "smooth viewport %zu: priority %d, %zu still or moving pairs, %u of %u jumped, its own motion %s%s%s\n", v, cur.viewports[v].priority, vp_list[v].size(), unsigned(vp_jumped[v]),
                    unsigned(vp_matched[v]), vp_back[v] >= 0 ? "found" : "not found", camera >= 0 && v == cur.instances[size_t(camera)].viewport ? ", the camera" : "", was_cut(uint32_t(v)) ? ", cut" : "");
    // a thing whose model (and node) is another each picture, such as an
    // animated head or a walker: its key has no pair, and the camera's motion
    // left a boy's head behind the car he sits in. Paired with one of those
    // listed near its matched neighbour's pair before: the one nearest to where
    // it would have been moving with that neighbour, or standing still, if it
    // is right there (TECHNICAL 5b "Smoothing: a new model each picture")
    static const bool no_turn = getenv("M3_SMOOTH_NO_TURN") != nullptr;   // debug: as before
    size_t by_turn = 0;
    auto pair_by_turn = [&](size_t i, size_t beside_i) {
        const SceneInstance &c = cur.instances[i], &n = cur.instances[beside_i];
        if (match[i] >= 0 || hold[i] || match[beside_i] < 0 || n.viewport != c.viewport || c.viewport >= cur.viewports.size()) return;
        float ways[2][4][3];   // the neighbour's motion, the camera's
        int nw = 0;
        const SceneInstance& np = prev.instances[size_t(match[beside_i])];
        float k[4][3];
        if (!spin[beside_i] && motion(n.m, np.m, k)) affine_mul(c.m, k, ways[nw++]);
        const int32_t by = vp_back[c.viewport] >= 0 ? vp_back[c.viewport] : borrowed[c.viewport] ? camera : -1;
        if (by >= 0) { std::memcpy(k, back[size_t(by)].data(), sizeof k); affine_mul(c.m, k, ways[nw++]); }
        constexpr int64_t LOOK = 8;   // so far along the list
        const int64_t at = match[beside_i];
        int32_t best = -1;
        float bd = 0.2f * cur.unit;
        for (int64_t j = std::max<int64_t>(0, at - LOOK); j <= at + LOOK && j < int64_t(prev.instances.size()); j++) {
            const SceneInstance& p = prev.instances[size_t(j)];
            if (taken[size_t(j)] || p.viewport != c.viewport || jumped(p.m, c.m)) continue;
            for (int w = 0; w < nw; w++) {
                const float e = std::hypot(p.m[3][0] - ways[w][3][0], p.m[3][1] - ways[w][3][1], p.m[3][2] - ways[w][3][2]);
                if (e < bd) { bd = e; best = int32_t(j); }
            }
        }
        if (best < 0) return;
        match[i] = best; taken[size_t(best)] = 1; by_turn++;
    };
    if (!no_turn && cur.viewports.size() == prev.viewports.size()) {
        for (size_t i = 1; i < cur.instances.size(); i++) pair_by_turn(i, i - 1);
        for (size_t i = cur.instances.size() - 1; i-- > 0;) pair_by_turn(i, i + 1);
    }
    if (print_smooth) fprintf(stderr, "smooth: %zu paired by their turn in the list\n", by_turn);
    thread_local std::vector<uint32_t> wrong;
    wrong.clear();
    for (uint32_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        if (match[i] < 0 || c.viewport >= cur.viewports.size() || !borrowed[c.viewport]) continue;
        if (moved(c, prev.instances[size_t(match[i])], camera) < MOVER) continue;
        taken[size_t(match[i])] = 0;
        match[i] = -1; spin[i] = 0;
        wrong.push_back(i);
    }
    for (uint32_t i : wrong) {   // paired again, by the world's place this time
        const SceneInstance& c = cur.instances[i];
        float best = MOVER;
        for (uint32_t j = 0; j < prev.instances.size(); j++) {
            if (taken[j] || prev.instances[j].key != c.key) continue;
            const float e = moved(c, prev.instances[j], camera);
            if (e < best) { best = e; match[i] = int32_t(j); }
        }
        if (match[i] < 0) continue;
        taken[size_t(match[i])] = 1;
        const int jump = jumped(prev.instances[size_t(match[i])].m, c.m);
        if (jump == 2) match[i] = -1;
        else spin[i] = jump == 1;
    }
    if (print_slide && !wrong.empty()) {
        size_t again = 0;
        for (uint32_t i : wrong) again += match[i] >= 0;
        fprintf(stderr, "smooth: %zu movers paired wrong, %zu paired again\n", wrong.size(), again);
    }
    // the motion of the nearest mover that only moved (a wheel turns too)
    auto beside = [&](const SceneInstance& c) {
        int32_t best = camera;
        float bd = INFINITY;
        for (uint32_t i : vp_list[c.viewport]) {
            if (match[i] < 0 || spin[i]) continue;
            const float* q = cur.instances[i].m[3];
            const float d = (q[0] - c.m[3][0]) * (q[0] - c.m[3][0]) + (q[1] - c.m[3][1]) * (q[1] - c.m[3][1]) + (q[2] - c.m[3][2]) * (q[2] - c.m[3][2]);
            if (d >= bd) continue;
            float b[4][3], turn = 0;
            if (!motion(cur.instances[i].m, prev.instances[size_t(match[i])].m, b)) continue;
            for (int k = 0; k < 9; k++) turn = std::max(turn, std::fabs(b[k / 3][k % 3] - back[size_t(camera)][size_t(k)]));
            if (turn > 0.02f) continue;
            std::memcpy(back[i].data(), b, sizeof b);   // (paired again since: its new one)
            bd = d; best = int32_t(i);
        }
        return best;
    };
    size_t unpaired = 0;
    for (size_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        if (match[i] < 0 || c.viewport >= cur.viewports.size() || vp_back[c.viewport] < 0) continue;
        float k[4][3], pred[4][3];
        std::memcpy(k, back[size_t(vp_back[c.viewport])].data(), sizeof k);
        affine_mul(c.m, k, pred);
        const float* a = prev.instances[size_t(match[i])].m[3];
        const float e = std::sqrt((a[0] - pred[3][0]) * (a[0] - pred[3][0]) + (a[1] - pred[3][1]) * (a[1] - pred[3][1]) + (a[2] - pred[3][2]) * (a[2] - pred[3][2]));
        if (print_slide && e > cur.unit) fprintf(stderr, "smooth slide: key %llx %.1f in the world%s, vp %u at %.0f %.0f %.0f, %u+%u vertices\n", (unsigned long long)c.key, e, e > slide * cur.unit ? " (unpaired)" : "", c.viewport, c.m[3][0], c.m[3][1], c.m[3][2], c.opaque_count, c.alpha_count);
        // (a plane the camera flies beside goes 20 m a picture and hardly moves for the eye: one thing)
        if (e > slide * cur.unit && std::hypot(a[0] - c.m[3][0], a[1] - c.m[3][1], a[2] - c.m[3][2]) > slide * cur.unit) { match[i] = -1; spin[i] = 0; unpaired++; }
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
    out.hidden = cur.hidden;
    out.point_lights = cur.point_lights;   // (the frame's own: they do not move with the smoothing)
    out.models = cur.models; out.polygons = cur.polygons; out.nodes = cur.nodes;
    out.scroll_fog = cur.scroll_fog;
    out.mirror = cur.mirror;
    out.backdrop = cur.backdrop;
    out.water = cur.water;
    out.reflections = cur.reflections;
    out.reflect_sky = cur.reflect_sky;
    out.wet = cur.wet;   // (its matrix: below)
    out.shadow = cur.shadow;   // (its matrix goes between below, unless the camera cut)
    if (cur.water.on && prev.water.on && cur.water.time > prev.water.time && cur.water.time - prev.water.time < 0.5f)
        out.water.time = prev.water.time + (cur.water.time - prev.water.time) * t;
    if (cur.shadow.on && prev.shadow.on) {
        // cut: a viewport of casters stays as cur (as its models do, below)
        bool cut = false;
        for (const SceneInstance& c : cur.instances)
            cut = cut || (c.caster && c.viewport < cur.viewports.size() && was_cut(c.viewport));
        if (!cut)   // each foot between its two places, as its caster
            for (SceneShadow::Foot& f : out.shadow.feet) {
                const SceneShadow::Foot* from = nullptr;
                const float near_foot = 4.0f * f.soft * cur.shadow.unit;
                float bd = near_foot * near_foot;
                for (const SceneShadow::Foot& p : prev.shadow.feet) {
                    const float x = p.at[0] - f.at[0], y = p.at[1] - f.at[1], z = p.at[2] - f.at[2], d = x * x + y * y + z * z;
                    if (d < bd) { bd = d; from = &p; }
                }
                if (!from) continue;
                for (int j = 0; j < 3; j++) {
                    f.at[j] = from->at[j] + (f.at[j] - from->at[j]) * t;
                    f.side[j] = from->side[j] + (f.side[j] - from->side[j]) * t;
                    f.along[j] = from->along[j] + (f.along[j] - from->along[j]) * t;
                }
            }
        if (!cut)
            for (int a = 0; a < 4; a++)
                for (int b = 0; b < 3; b++) out.shadow.world[a][b] = prev.shadow.world[a][b] + (cur.shadow.world[a][b] - prev.shadow.world[a][b]) * t;
    }
    if (cur.wet.on && prev.wet.on && camera >= 0 && !was_cut(cur.instances[size_t(camera)].viewport))
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 3; b++) out.wet.world[a][b] = prev.wet.world[a][b] + (cur.wet.world[a][b] - prev.wet.world[a][b]) * t;
    // motion blur (TECHNICAL 5t): the camera's motion, and below what moves otherwise
    out.motion.on = blur && camera >= 0 && !was_cut(cur.instances[size_t(camera)].viewport);
    out.motion.movers.clear();
    out.motion.streaks.clear();
    if (out.motion.on) std::memcpy(out.motion.camera, back[size_t(camera)].data(), sizeof out.motion.camera);
    // a spark: one to four see-through textured polygons of its own light, longer than wide (smoke's are square), that
    // is not where anything was (a fence is): each picture's sparks are new things, so their motion is not known
    auto streak = [&](uint32_t i) {
        const SceneInstance& c = cur.instances[i];
        if (match[i] >= 0 || c.opaque_count || !c.alpha_count || c.alpha_count > 24 || c.alpha_count % 6 || cur.viewports[c.viewport].priority >= 3) return false;
        uint32_t narrow = 0;
        for (uint32_t q = 0; q < c.alpha_count; q += 6) {
            const SceneVertex* v = &cur.alpha[c.first_alpha + q];
            constexpr uint32_t KIND = 1u | 1u << 6, LIT = 1u << 28;   // textured, by its texture's alpha
            if ((v->flags & (KIND | LIT)) != KIND) return false;
            float side[3];
            for (int k = 0; k < 3; k++) {
                const float *a = v[k].pos, *b = v[(k + 1) % 3].pos;
                side[k] = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
            }
            std::sort(side, side + 3);   // (the longest: across the corner)
            narrow += side[1] > 1.5f * side[0];
        }
        return narrow * 12 >= c.alpha_count;   // half of them
    };
    auto note_mover = [&](uint32_t i, const float (&pm)[4][3]) {
        const SceneInstance& c = cur.instances[i];
        if (!c.opaque_count || cur.viewports[c.viewport].priority >= 3) return;
        SceneMotion::Mover m{i, {}};
        float then[4][3];
        std::memcpy(then, pm, sizeof then);
        if (spin[i]) std::memcpy(then, c.m, 9 * sizeof(float));   // (a wheel: how far it turned is not known)
        if (!motion(c.m, then, m.back)) return;
        // as the camera's within a pixel or so, at three of its corners: still scenery
        bool still = true;
        for (uint32_t k : {0u, c.opaque_count / 2, c.opaque_count - 1}) {
            const float* p = cur.opaque[c.first_opaque + k].pos;
            float e = 0;
            for (int j = 0; j < 3; j++) {
                const float d = m.back[3][j] - out.motion.camera[3][j] + p[0] * (m.back[0][j] - out.motion.camera[0][j]) + p[1] * (m.back[1][j] - out.motion.camera[1][j]) +
                                p[2] * (m.back[2][j] - out.motion.camera[2][j]);
                e += d * d;
            }
            still = still && e < 1e-6f * (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        }
        if (!still) out.motion.movers.push_back(m);
    };
    static const bool no_place = getenv("M3_SMOOTH_NO_PLACE") != nullptr;
    for (size_t i = 0; i < cur.instances.size(); i++) {
        const SceneInstance& c = cur.instances[i];
        if (c.viewport >= cur.viewports.size()) continue;
        if (out.motion.on && streak(uint32_t(i))) out.motion.streaks.push_back(uint32_t(i));   // (sparks alone in a viewport: it counts as cut)
        if (was_cut(c.viewport) || hold[i]) continue;   // the camera cut: as cur
        // what the eye follows stays sharp however it turns or is thrown about (a spin, a wall), and new parts of it too
        if (out.motion.on && c.followed && c.opaque_count) out.motion.movers.push_back({uint32_t(i), {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}});
        float pm[4][3];
        if (match[i] >= 0) std::memcpy(pm, prev.instances[size_t(match[i])].m, sizeof pm);
        else if (vp_back[c.viewport] >= 0 && !no_place) {   // new or jumped (debug: M3_SMOOTH_NO_PLACE draws them as cur): where the camera's motion puts it
            float k[4][3];
            std::memcpy(k, back[size_t(vp_back[c.viewport])].data(), sizeof k);
            affine_mul(c.m, k, pm);
            placed++;
        } else if (borrowed[c.viewport] && !no_place) {   // a car come into the list, or of another level of detail: as its neighbour moved
            float k[4][3];
            std::memcpy(k, back[size_t(beside(c))].data(), sizeof k);
            affine_mul(c.m, k, pm);
            placed++;
        } else continue;
        if (out.motion.on && !c.followed) note_mover(uint32_t(i), pm);
        float mt[4][3], d[4][3];
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 3; b++) mt[a][b] = (a < 3 && spin[i]) ? c.m[a][b] : pm[a][b] + (c.m[a][b] - pm[a][b]) * t;
        if (!motion(c.m, mt, d)) continue;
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
        if (c.caster) move(out.hidden, c.first_hidden, c.hidden_count);
    }
    if (print_smooth && blur) {
        size_t f = 0;
        for (const SceneInstance& c : cur.instances) f += c.followed;
        fprintf(stderr, "smooth: motion %s, %zu movers, %zu streaks, %zu instances followed\n", out.motion.on ? "known" : "not known", out.motion.movers.size(), out.motion.streaks.size(), f);
    }
    if (print_smooth)   // debug
        fprintf(stderr, "smooth: %zu new or jumped placed by their viewport's camera motion; %.3f ms in all\n", placed,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - between_t0).count());
    return true;
}

} // namespace m3
