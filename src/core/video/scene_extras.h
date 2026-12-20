// What a game adds to the scene walk (core split phase 1 step 3; TECHNICAL 18
// "The core split, step 3a: scene extras (the dome)" and "step 3b: the cars'
// nodes"). The core's walk knows no game: a game's object, set in
// Scene::extras, may replace a culling node of the frame's own memories by
// models of its own (walked in other memories, at matrices relative to the
// camera), swap a node for another one, leave out or add to a car's nodes
// (display-list nodes at depth 2) and move a viewport's eye. Every call is
// per node, per viewport or once a walk: never per polygon. A hook is added
// here when something calls it.
#pragma once
#include <cstdint>
#include <vector>

namespace m3 {

struct Real3D;
struct Scene;

// what a game's hook may draw with (the walk itself): models of the frame's
// memories or of its own, at matrices on the walk's stack. Matrices are row
// vectors (p = v * m): rows 0-2 linear, 3 the translation; 12 floats are a
// matrix's rows 0-3, columns 0-2 (the 4th column 0, 0, 0, 1)
struct SceneDraw {
    using Mat4 = const float (*)[4];   // a 4x4 matrix's rows
    virtual ~SceneDraw() = default;
    // the matrix on top of the stack (a car node's: its own times its parent's; or the last pushed)
    virtual Mat4 top() const = 0;
    // its translation in view space (through the viewport's coordinate system)
    virtual void top_view(float t[3]) const = 0;
    // the viewport's coordinate system (diagonal scales, row 3 the eye's shift)
    virtual Mat4 coord() const = 0;
    virtual Scene& scene() = 0;
    // stack places left (a draw takes one, a push one)
    virtual int room() const = 0;
    // a new top: rel times base (rel null: base itself; base null: the top)
    virtual void push(const float* rel12, const float (*base)[4]) = 0;
    virtual void pop() = 0;
    // `node` walked in `mem` (null: the frame's own) at rel12 times the top
    // (null: the top); key_salt is XORed into its models' keys (smoothing
    // matches them to themselves); alone: the node's siblings not followed
    virtual void draw(const Real3D* mem, uint32_t node, const float* rel12, uint64_t key_salt, bool alone) = 0;
};

struct SceneExtras {
    virtual ~SceneExtras() = default;

    // once a walk (Scene::build), first; picture: pictures built so far (counted by the core, every build)
    virtual void begin(uint32_t picture) const { (void)picture; }

    // a culling node of the frame's own memories (not a display list, not
    // below a node in culling RAM, not inside a substitute): walked as it is,
    // replaced (with its children) by this walk's substitute (drawn once, at
    // the first replaced node), or swapped for `node` walked in `mem` under
    // its matrix
    enum class At : uint8_t { Walk, Replace, Swap };
    struct NodeAsk {
        uint32_t addr = 0;
        uint32_t top = 0;             // the viewport's first node
        uint32_t* state = nullptr;    // the game's own, per walk (0 at its start)
        const Real3D* mem = nullptr;  // Swap: the memories and the node walked in its place
        uint32_t node = 0;
    };
    virtual At at_node(NodeAsk&) const { return At::Walk; }

    // what is drawn in place of the replaced nodes: nodes in `mem`, each at
    // `m` (12 floats, rows 0-2 linear, 3 the translation) relative to the
    // camera; `light` its baked light (4 slots of sun, sky bytes a polygon,
    // `light_polys` polygons) or null; the viewport's lighting from here on
    // (11 floats: sun in world space, intensity, ambient, fog colour,
    // density, start, ambient) or null to keep the game's
    struct Item {
        uint32_t node;
        const float* m;
        const uint8_t* light;
        uint32_t light_polys;
    };
    struct Substitute {
        const Real3D* mem = nullptr;
        std::vector<Item> items;
        const float* light = nullptr;
    };
    // once a walk: the camera's world position and its world -> view matrix
    // (row vectors, rows 0-2 linear, 3 the translation); baked_light: the
    // setting "Baked light"
    virtual void substitute(Scene&, const float cam[3], const float view[4][4], bool baked_light, Substitute& out) const {
        (void)cam; (void)view; (void)baked_light; (void)out;
    }

    // a viewport, before its nodes are walked (its coordinate system made):
    // pri its priority (3 the HUD's); eye: the coordinate system's row 3,
    // which the game may change (the eye moved)
    virtual void viewport_begin(int pri, float eye[3]) const { (void)pri; (void)eye; }
    // the viewport's nodes walked; node depth 2 as at a car's node
    virtual void viewport_end(SceneDraw&) const {}

    // a display-list node at depth 2 of the frame's own memories (Model 3
    // racing games put a car's body, shadow, wheels and smoke there), when
    // its matrix is on the stack (SceneDraw::top) and before its children:
    // walked, or left out with them
    struct CarNode {
        uint32_t addr = 0;
        uint32_t flags = 0;           // its word 0
        uint32_t child = 0;           // its child pointer
        uint32_t matrix = 0;          // its matrix's index in the viewport's table (0: none)
        uint32_t top = 0;             // the viewport's first node
        bool placed = false;          // own: its own matrix (from the table, or a translation alone)
        bool moved_only = false;      // a translation alone (word 0 bit 4)
        float own[4][4] = {};
        float parent[4][4] = {};      // the stack below it (the viewport's world -> view, before the coordinate system)
        const uint32_t* vrom = nullptr;   // the frame's memories' VROM (which game's)
    };
    enum class Car : uint8_t { Walk, Hide };
    virtual Car at_car_node(const CarNode&, SceneDraw&) const { return Car::Walk; }
    // after a walked car node: `vertices` made below it; the top is its matrix again
    virtual void after_car_node(const CarNode&, uint32_t vertices, SceneDraw&) const { (void)vertices; }
};

} // namespace m3
