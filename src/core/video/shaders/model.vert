#version 450
// Real3D polygons: view-space positions projected like the Real3D (MAME's
// construction): x and y scaled by the viewport's frustum, w = -z.
// Reversed depth (depth = near / w; near from the renderer, 0.001).
layout(location = 0) in vec3 pos;
layout(location = 1) in vec2 uv;
layout(location = 2) in float shade;
layout(location = 3) in uint color;
layout(location = 4) in uint tex0;
layout(location = 5) in uint flags;
layout(location = 6) in vec3 normal;
layout(location = 7) in vec2 probe;    // the sun's and ambient's scales (light along the track; per vertex on the scenery: baked)
layout(location = 8) in uint lights;   // the viewport's point lights that reach this polygon (bits)
layout(location = 9) in float lod;     // the texture level's base (a microtexture's; TECHNICAL 5x)
// proj: sx, sy, near, x shift; fog: rgb, ambient; fogp: density, start, the
// sun's ambient, lighting (0 arcade, 1 enhanced); sun: direction, intensity
layout(push_constant) uniform PC { vec4 proj; vec4 fog; vec4 fogp; vec4 sun; vec4 opt; vec4 lights; } pc;
layout(location = 0) out vec2 o_uv;
layout(location = 1) out float o_shade;
layout(location = 2) flat out vec4 o_color;
layout(location = 3) flat out uint o_tex0;
layout(location = 4) flat out uint o_flags;
layout(location = 5) out float o_depth;   // distance along the view axis (fog)
layout(location = 6) out vec3 o_normal;
layout(location = 7) out vec2 o_probe;
layout(location = 8) out vec3 o_vpos;    // view space (point lights)
layout(location = 9) flat out uint o_lights;
layout(location = 10) flat out float o_lod;
invariant gl_Position;   // (layer 1's depth pass and its colour pass meet exactly)
void main() {
    float w = -pos.z;
    // proj.w: a sideways shift in clip space (the widescreen HUD spread);
    // lights.y: the eye's height in an off-centre frustum
    gl_Position = vec4(pos.x * pc.proj.x * 0.5 + pc.proj.w * w, pos.y * pc.proj.y * 0.5 + pc.lights.y * w, pc.proj.z, w);
    o_uv = uv;
    o_shade = shade;
    o_color = unpackUnorm4x8(color);
    o_tex0 = tex0;
    o_flags = flags;
    o_depth = -pos.z;
    o_normal = normal;
    o_probe = probe;
    o_lights = lights;
    o_lod = lod;
    o_vpos = pos;
}
