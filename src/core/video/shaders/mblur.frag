#version 450
#extension GL_GOOGLE_include_directive : require
// Motion blur (TECHNICAL 5t; mblur.cpp): the 3D's picture smeared along each
// pixel's own way since the picture before, as a camera's open shutter does.
// PASS 0: how far still scenery moves on the screen, from the depth and the
//         camera's motion, at half the size; 1: the same for a moving thing's
//         polygons, where they are the nearest; 2: the longest way in each
//         tile; 3: the longest of it and its 8 neighbours; 4: the picture,
//         gathered along it; 5 (after 1): sparks, which stand still. (The way of McGuire and others, "A Reconstruction
//         Filter for Plausible Motion Blur", 2012: what is in front smears
//         over what is behind it, never the other way about.)
#if PASS <= 1 || PASS == 5
#ifdef MS
layout(set = 0, binding = 0) uniform sampler2DMS depths;   // the 3D's: near / w, 0 nothing drawn
#else
layout(set = 0, binding = 0) uniform sampler2D depths;
#endif
#endif
#if PASS == 2 || PASS == 4
layout(set = 0, binding = 1) uniform sampler2D ways;       // xy half the smear's length (the 3D's pixels), z the distance
#endif
#if PASS == 3
layout(set = 0, binding = 2) uniform sampler2D tiles;      // pass 2's
#endif
#if PASS == 4
layout(set = 0, binding = 3) uniform sampler2D longest;    // pass 3's
layout(set = 0, binding = 4) uniform sampler2D picture;
#endif
layout(push_constant) uniform PC {
    vec4 proj;      // model.vert's: scale x, y; shift x, y
    vec4 rect;      // the viewport in the 3D's pixels: place, size
    vec4 back[3];   // view space now -> a picture ago: a row for each of x, y, z
    vec4 size;      // x the near plane, y the part of a picture's time the shutter is open, z the longest half smear (pixels), w a tile's size (texels of pass 0)
} pc;
layout(constant_id = 0) const int SAMPLES = 16;
layout(constant_id = 1) const int SHOW = 0;       // M3_MBLUR_SHOW: the ways as colours
layout(location = 0) out vec4 o;

#if PASS <= 1
vec2 on_screen(vec3 p) {
    vec2 ndc = p.xy * pc.proj.xy * 0.5 / -p.z + pc.proj.zw;
    return pc.rect.xy + (ndc * 0.5 + 0.5) * pc.rect.zw;
}
vec4 way(vec3 now) {
    vec4 p = vec4(now, 1.0);
    vec3 was = vec3(dot(pc.back[0], p), dot(pc.back[1], p), dot(pc.back[2], p));
    if (was.z > -pc.size.x) was = vec3(was.xy, -pc.size.x);   // (it was behind the eye: off the picture's edge)
    vec2 v = (on_screen(now) - on_screen(was)) * 0.5 * pc.size.y;
    float l = length(v);
    if (!(l < 1e6)) return vec4(0.0, 0.0, -now.z, 0.0);
    return vec4(l > pc.size.z ? v * (pc.size.z / l) : v, -now.z, 0.0);
}
#endif

#if PASS == 0
void main() {
    ivec2 p = min(ivec2(gl_FragCoord.xy) * 2, textureSize(depths
#ifndef MS
        , 0
#endif
        ) - 1);
    float d = texelFetch(depths, p, 0).r, w = d > 0.0 ? min(pc.size.x / d, 6e4) : 6e4;   // (nothing there: the sky, as far as can be)
    vec2 ndc = (vec2(p) + 0.5 - pc.rect.xy) / pc.rect.zw * 2.0 - 1.0;
    o = way(vec3((ndc - pc.proj.zw) * 2.0 / pc.proj.xy * w, -w));
}

#elif PASS == 1
layout(location = 0) in vec3 i_pos;
void main() {
    ivec2 p = min(ivec2(gl_FragCoord.xy) * 2, textureSize(depths
#ifndef MS
        , 0
#endif
        ) - 1);
    // hidden by something nearer (a little room: the depth is another place's in the pixel)
    if (gl_FragCoord.z < texelFetch(depths, p, 0).r * 0.97) discard;
    o = way(i_pos);
    // a car keeping up with the eye stays sharp: its bounce is a few pixels a picture, and smeared it is only hard to look at
    o.xy *= smoothstep(0.15, 0.5, length(o.xy) / pc.size.z);
}

#elif PASS == 5
// a spark is a streak already, and leaves no depth: without a way of its own it smears as the wall behind it.
// Only where its texture shows: round it the wall still smears
layout(set = 0, binding = 5) uniform usampler2DArray sheets;
layout(location = 0) in vec3 i_pos;
layout(location = 1) in vec2 i_uv;
layout(location = 2) flat in uvec3 i_look;
#define i_flags i_look.z
#include "texel.glsl"
void main() {
    ivec2 p = min(ivec2(gl_FragCoord.xy) * 2, textureSize(depths
#ifndef MS
        , 0
#endif
        ) - 1);
    if (gl_FragCoord.z < texelFetch(depths, p, 0).r * 0.97) discard;
    uint t = i_look.y;
    ivec2 base = ivec2(int(t & 63u) * 32, int((t >> 6) & 31u) * 32), size = ivec2(32 << int((t >> 11) & 7u), 32 << int((t >> 14) & 7u));
    if (bilinear(i_uv, base, size, (t >> 20) & 3u, (t >> 17) & 7u).a * float(i_look.x) / 255.0 < 0.25) discard;
    o = vec4(0.0, 0.0, -i_pos.z, 0.0);
}

#elif PASS == 2
void main() {
    int t = int(pc.size.w);
    ivec2 at = ivec2(gl_FragCoord.xy) * t, last = textureSize(ways, 0) - 1;
    vec2 most = vec2(0.0);
    float m = 0.0, least = 1e12;   // (z: the shortest way, to tell a tile that moves all alike)
    for (int y = 0; y < t; y++)
        for (int x = 0; x < t; x++) {
            vec2 v = texelFetch(ways, min(at + ivec2(x, y), last), 0).xy;
            float l = dot(v, v);
            if (l > m) { m = l; most = v; }
            least = min(least, l);
        }
    o = vec4(most, sqrt(least), 0.0);
}

#elif PASS == 3
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy), last = textureSize(tiles, 0) - 1;
    vec2 most = vec2(0.0);
    float m = -1.0, least = 1e12;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            vec3 it = texelFetch(tiles, clamp(at + ivec2(x, y), ivec2(0), last), 0).xyz;
            vec2 v = it.xy;
            float l = dot(v, v);
            least = min(least, it.z);
            if (l > m) { m = l; most = v; }
        }
    o = vec4(most, least, 0.0);
}

#else
// 1 where a is in front of b or level with it, 0 well behind it
float before(float a, float b) { return clamp(1.0 - (a - b) / (0.05 * min(a, b)), 0.0, 1.0); }
float cone(float d, float l) { return clamp(1.0 - d / l, 0.0, 1.0); }
void main() {
    vec2 at = gl_FragCoord.xy, px = 1.0 / vec2(textureSize(picture, 0));
    ivec2 last = textureSize(ways, 0) - 1;
    vec3 c = texelFetch(picture, ivec2(at), 0).rgb;
    vec3 mine = texelFetch(ways, min(ivec2(at) / 2, last), 0).xyz;
    if (SHOW != 0) { o = vec4(0.5 + mine.xy / pc.size.z * 0.5, 0.5, 1.0); return; }
    // (a fixed pattern of noise, Jimenez's: the steps between samples unseen, and still from picture to picture)
    float noise = fract(52.9829189 * fract(dot(floor(at), vec2(0.06711056, 0.00583715))));
    vec2 off = (vec2(noise, fract(noise * 7.13)) - 0.5) * pc.size.w;   // the tiles' edges broken up
    vec3 tile = texelFetch(longest, clamp(ivec2((at * 0.5 + off * 0.5) / pc.size.w), ivec2(0), textureSize(longest, 0) - 1), 0).xyz;
    vec2 far = tile.xy;
    float lf = length(far), lm = max(length(mine.xy), 0.5);
    if (lf < 0.75) { o = vec4(c, 1.0); return; }
    if (tile.z > 0.5 * lf) {   // all of it moves much alike (the road, a wall): nothing to hold apart, a plain mean along the way
        vec2 lo = pc.rect.xy + 0.5, hi = pc.rect.xy + pc.rect.zw - 0.5;
        int n = SAMPLES / 2;
        for (int i = 0; i < n; i++) c += textureLod(picture, clamp(at + mine.xy * ((float(i) + noise) / float(n) * 2.0 - 1.0), lo, hi) * px, 0.0).rgb;
        o = vec4(c / float(n + 1), 1.0);
        return;
    }
    // every other sample goes the pixel's own way, where it has one
    vec2 own = lm > 1.0 ? mine.xy : far;
    float weight = float(SAMPLES) * 0.5 / lm;
    vec3 sum = c * weight;
    for (int i = 0; i < SAMPLES; i++) {
        float t = (float(i) + noise) / float(SAMPLES) * 2.0 - 1.0;
        vec2 step_ = (i & 1) == 0 ? far : own, q = at + step_ * t;
        if (q.x < pc.rect.x || q.y < pc.rect.y || q.x >= pc.rect.x + pc.rect.z || q.y >= pc.rect.y + pc.rect.w) continue;
        float d = length(step_ * t);
        vec3 it = texelFetch(ways, clamp(ivec2(q * 0.5), ivec2(0), last), 0).xyz;
        float li = max(length(it.xy), 0.5);
        float w = before(it.z, mine.z) * cone(d, li) + before(mine.z, it.z) * cone(d, lm)
                + 2.0 * (1.0 - smoothstep(0.95, 1.05, d / min(li, lm)));
        sum += textureLod(picture, q * px, 0.0).rgb * w;
        weight += w;
    }
    o = vec4(sum / weight, 1.0);
}
#endif
