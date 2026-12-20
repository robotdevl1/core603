// What a game adds to the scene walk (core split phase 1 step 3; TECHNICAL 18
// "The core split, step 3a: scene extras (the dome)"). The core's walk knows
// no game: a game's object, set in Scene::extras, may replace a culling node
// of the frame's own memories by models of its own (walked in other
// memories, at matrices relative to the camera) or swap a node for another
// one. Every call is per node or once a walk: never per polygon. A hook is
// added here when something calls it.
#pragma once
#include <cstdint>
#include <vector>

namespace m3 {

struct Real3D;
struct Scene;

struct SceneExtras {
    virtual ~SceneExtras() = default;

    // a culling node of the frame's own memories (not a display list, not
    // below a node in culling RAM, not inside a substitute): walked as it is,
    // replaced (with its children) by this walk's substitute (drawn once, at
    // the first replaced node), or swapped for `node` walked in `mem` under
    // its matrix
    enum class At : uint8_t { Walk, Replace, Swap };
    struct NodeAsk {
        uint32_t addr = 0;
        bool cars_viewport = false;   // its viewport is the one the player's car is drawn in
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
};

} // namespace m3
