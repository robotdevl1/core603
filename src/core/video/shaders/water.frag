#version 450
#extension GL_GOOGLE_include_directive : require
// Water with moving ripples (TECHNICAL 5e "The water pass"; Scene::water):
// polygons with flags bit 30, flat water seen from above, drawn over a copy of
// the picture so far. That picture holds the world mirrored below the surface
// (a game of this board draws its reflections so) and what is under the water
// (flags bit 31: marked by the copy's alpha).
layout(set = 0, binding = 0) uniform usampler2DArray sheets;
layout(set = 1, binding = 0) uniform sampler2D picture;    // the copy, one sample a pixel
#ifdef MS
layout(set = 1, binding = 1) uniform sampler2DMS depths;   // the 3D's depth (near / w; 0 nothing drawn)
#else
layout(set = 1, binding = 1) uniform sampler2D depths;
#endif
layout(set = 1, binding = 2) uniform Water {
    vec4 ax;      // view space: the lake's x axis; w the time (s)
    vec4 az;      // its z axis; w the ripples' length (the longest wave, units)
    vec4 up;      // away from the water; w the ripples' slope
    vec4 sun;     // towards the sun; w the glints' strength
    vec4 body;    // the water's own colour; w how much of the polygon's texture is in it
    vec4 look;    // x reflection looking straight down, y at a grazing angle, z the marked things' strength, w ripple speed
    vec4 view;    // the viewport's size in pixels; z 1: plain (debug: the polygon as model.frag draws it)
} wa;
layout(location = 0) in vec2 i_uv;
layout(location = 1) in float i_shade;
layout(location = 2) flat in vec4 i_color;
layout(location = 3) flat in uint i_tex0;
layout(location = 4) flat in uint i_flags;
layout(location = 5) in float i_depth;
layout(location = 7) in vec2 i_lake;      // the place on the lake (x, z), in the probe's slot
layout(location = 8) in vec3 i_vpos;
layout(push_constant) uniform PC { vec4 proj; vec4 fog; vec4 fogp; vec4 sun; vec4 opt; vec4 lights; } pc;
layout(location = 0) out vec4 o;
layout(location = 1) out vec4 o_glow;
#include "texel.glsl"

// a lattice point's random gradient
vec2 grad(ivec2 p) {
    uint h = uint(p.x) * 0x9E3779B1u ^ uint(p.y) * 0x85EBCA77u;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h ^= h >> 12;
    float a = float(h & 0xffffu) * (6.2831853 / 65536.0);
    return vec2(cos(a), sin(a));
}

// gradient noise's slope at p (its derivatives; its height is not needed)
vec2 noise_slope(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    vec2 a = grad(i), b = grad(i + ivec2(1, 0)), c = grad(i + ivec2(0, 1)), d = grad(i + ivec2(1, 1));
    float va = dot(a, f), vb = dot(b, f - vec2(1, 0)), vc = dot(c, f - vec2(0, 1)), vd = dot(d, f - vec2(1, 1));
    return a + u.x * (b - a) + u.y * (c - a) + u.x * u.y * (a - b - c + d)
         + du * (u.yx * (va - vb - vc + vd) + vec2(vb, vc) - va);
}

float depth_at(ivec2 p) { return texelFetch(depths, clamp(p, ivec2(0), textureSize(picture, 0) - 1), 0).r; }

void main() {
    // the polygon's own colour, as model.frag has it (arcade filter)
    vec4 t = vec4(1.0);
    if ((i_flags & 1u) != 0u) {
        ivec2 base = ivec2(int(i_tex0 & 63u) * 32, int((i_tex0 >> 6) & 31u) * 32);
        ivec2 size = ivec2(32 << int((i_tex0 >> 11) & 7u), 32 << int((i_tex0 >> 14) & 7u));
        t = bilinear(i_uv, base, size, (i_tex0 >> 20) & 3u, (i_tex0 >> 17) & 7u);
    }
    vec3 own = t.rgb * ((i_flags & 1u) == 0u || (i_flags & 16u) != 0u ? i_color.rgb : vec3(1.0)) * i_shade;
    float f = float((i_flags >> 8) & 31u) / 16.0 * clamp(pc.fogp.y + i_depth * pc.fogp.x, 0.0, 1.0);
    vec3 fog = pc.fog.rgb * pc.fog.a;
    ivec2 here = ivec2(gl_FragCoord.xy);
    vec3 c;
    float glint = 0.0;
    if (wa.view.z > 0.5) {
        c = mix(texelFetch(picture, here, 0).rgb, mix(own, fog, f), i_color.a);
    } else {
        // the ripples' slope: four waves of noise, each half as long as the one
        // before, going their own ways; one too short for the pixel fades out
        float wave = wa.az.w, tm = wa.ax.w * wa.look.w;
        float foot = max(length(dFdx(i_lake)), length(dFdy(i_lake)));
        vec2 s = vec2(0.0);
        const vec2 way[4] = vec2[](vec2(0.8, 0.6), vec2(-0.5, 0.87), vec2(0.28, -0.96), vec2(-0.96, -0.28));
        float rough = 0.0;
        for (int k = 0; k < 4; k++) {
            float seen = 1.0 - smoothstep(0.15, 0.6, foot / wave);
            float amp = k == 0 ? 0.30 : k == 1 ? 0.30 : 0.22;
            // (shallow-to-deep water waves: the speed goes with the root of the length)
            if (seen > 0.0) s += amp * seen * noise_slope(i_lake / wave + way[k] * (tm / sqrt(wave)) + float(k) * 17.3);
            rough += amp * (1.0 - seen);
            wave *= 0.5;
        }
        s *= wa.up.w;
        vec3 up = wa.up.xyz, n = normalize(up - s.x * wa.ax.xyz - s.y * wa.az.xyz);
        vec3 ray = normalize(i_vpos);
        float cosv = max(-dot(ray, up), 0.0);
        // the reflected ray, mirrored back below the surface: where it goes in
        // the mirrored world, as far on as what is seen there now
        vec3 r = reflect(ray, n);
        vec3 down = r - 2.0 * max(dot(r, up), 0.02) * up;
        float d0 = depth_at(here);
        float far = d0 > 0.0 ? pc.proj.z / d0 : 1e5;
        float on = clamp((far - i_depth) / max(-ray.z, 0.05), 0.0, 1e5);
        vec3 q = i_vpos + down * on;
        vec2 ndc0 = i_vpos.xy * pc.proj.xy * 0.5 / i_depth, ndc1 = q.xy * pc.proj.xy * 0.5 / max(-q.z, 1.0);
        vec2 shift = (ndc1 - ndc0) * 0.5 * wa.view.xy;
        // what is under the water bends a little only, as if just below
        q = i_vpos + down * min(on, 0.08 * wa.az.w);
        ndc1 = q.xy * pc.proj.xy * 0.5 / max(-q.z, 1.0);
        vec2 bend = (ndc1 - ndc0) * 0.5 * wa.view.xy;
        float most = 0.08 * wa.view.y;   // (pixels)
        shift *= most / (most + length(shift));
        // what stands before the water there is no reflection: less far, or not at all
        float mine = pc.proj.z / i_depth;
        for (int k = 0; k < 3 && depth_at(ivec2(gl_FragCoord.xy + shift)) > mine; k++) shift = k == 1 ? vec2(0.0) : shift * 0.4;
        vec2 px = 1.0 / vec2(textureSize(picture, 0));
        vec4 seen = textureLod(picture, (gl_FragCoord.xy + shift) * px, 0.0), under = textureLod(picture, (gl_FragCoord.xy + bend) * px, 0.0);
        if (depth_at(ivec2(gl_FragCoord.xy + bend)) > mine) under.a = 1.0;
        float mark = clamp((1.0 - under.a) / 0.75, 0.0, 1.0);
        // marked things are no reflection: the nearest other place along the
        // same column instead (all of them marked: the water's own colour)
        for (int k = 1; k < 5 && seen.a < 0.95; k++) {
            vec2 at = gl_FragCoord.xy + shift + vec2(0.0, float((k & 1) == 0 ? k : -k - 1) * most * 0.2);
            if (depth_at(ivec2(at)) <= mine) seen = textureLod(picture, at * px, 0.0);
        }
        // the small ripples no wave above draws: a little blur along the bend
        if (seen.a >= 0.95) {
            vec3 sum = seen.rgb * 2.0;
            float n3 = 2.0;
            for (int k = 0; k < 2; k++) {
                vec2 at = gl_FragCoord.xy + shift * (k == 0 ? 0.8 : 1.2);
                vec4 p = textureLod(picture, at * px, 0.0);
                if (p.a >= 0.95 && depth_at(ivec2(at)) <= mine) { sum += p.rgb; n3 += 1.0; }
            }
            seen.rgb = sum / n3;
        }
        // how much is reflected: Schlick's curve between the two ends given
        float fr = mix(wa.look.x, wa.look.y, pow(1.0 - max(-dot(ray, n), 0.0), 5.0));
        vec3 body = mix(wa.body.rgb, own, wa.body.w);
        body = mix(body, fog, f);
        c = mix(body, seen.rgb, seen.a < 0.95 ? 0.0 : fr);
        c = mix(c, under.rgb, mark * wa.look.z);
        // the sun on the ripples
        float a = max(dot(r, wa.sun.xyz), 0.0);
        glint = wa.sun.w * (pow(a, 180.0) + 0.25 * pow(a, 30.0) * rough) * (1.0 - f);
        c += glint * mix(vec3(1.0), seen.rgb / max(max(seen.r, max(seen.g, seen.b)), 0.05), 0.6);   // (a sunset's is gold)
    }
    c = mix(c, vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), pc.opt.x);
    o = vec4(min(c, vec3(2.5)), 1.0);   // (model.frag: HDR's most)
    o_glow = vec4(clamp(glint - 0.5, 0.0, 1.0) * step(pc.lights.z, 50.0), 0.0, 0.0, 1.0);
}
