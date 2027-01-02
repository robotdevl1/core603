#version 450
#extension GL_GOOGLE_include_directive : require
// Real3D texturing and shading. The texture sheets hold the raw 16-bit
// texels; the format is decoded here (formats 0, 1, 3, 5-7 as MAME 0.289
// decodes them; 2 and 4 and the contour forms as Supermodel reads them:
// TECHNICAL.md 5 "Decals").
layout(set = 0, binding = 0) uniform usampler2DArray sheets;
layout(location = 0) in vec2 i_uv;
layout(location = 1) in float i_shade;
layout(location = 2) flat in vec4 i_color;
layout(location = 3) flat in uint i_tex0;
layout(location = 4) flat in uint i_flags;
layout(location = 5) in float i_depth;
layout(location = 6) in vec3 i_normal;
layout(location = 8) in vec3 i_vpos;      // view space (point lights)
layout(location = 9) flat in uint i_lights;   // the point lights within reach of this polygon (bits)
layout(location = 10) flat in float i_lod;   // the texture level's base (TECHNICAL 5x, 5y)
layout(location = 7) in vec2 i_probe;   // light along the track: the sun's and ambient's scales (TECHNICAL 5d)
// opt: x how far the picture goes towards grey (0..1: the pause menu's race under it;
// the texture filter is FILTER below: 0 the arcade's bilinear, 1 smooth: the pixel's footprint,
// 2 sharp: smooth, and close textures upscaled by a bicubic filter),
// y 1: anti-aliased with alpha to coverage (opaque polygons' alpha test),
// z HDR (TECHNICAL 5m): how much further than white self-lit things shine (0: off), w the most a colour may reach (1 the HUD's)
// lights: x the viewport's first point light, y the eye's height in an off-centre frustum (model.vert),
// z, w bloom's glow thresholds: self-lit colour (luma), lit light above 1 (TECHNICAL 5d "Bloom")
// the texture filter fixed when the pipelines are made: only
// that filter's code is compiled in (the smooth and sharp filters' code made
// the Adreno 630 take 1.6-3 times as long with the arcade filter; TECHNICAL 17 "Phase 5c")
layout(constant_id = 0) const int FILTER = 0;
// 1: smooth and sharp read the game's own smaller copies of a texture (TECHNICAL 5y); 0 its full size only
layout(constant_id = 5) const int MIPS = 1;
// a depth-only pass's least alpha for a translucent texel to count (1/32 as
// drawn; layer 0's nearest: a soft texture's nearly solid texels, TECHNICAL 5
// "Translucency layers: layer 0 too", "layer 0's glass"; above 0.9 the solid pass,
// "solid texels under glass")
layout(constant_id = 1) const float DEPTH_ALPHA = 1.0 / 32.0;
layout(push_constant) uniform PC { vec4 proj; vec4 fog; vec4 fogp; vec4 sun; vec4 opt; vec4 lights; } pc;
// the viewport's numbers beyond the push constants (128 bytes are all Vulkan
// promises; vk_renderer.cpp ViewData, one a viewport by a dynamic offset).
// spot: the spotlight's ellipse, its centre (output pixels) and 1 / radii;
// spotc: its colour, w 1 when on, + 2 * its colour on fog (0-7: 4 red, 2 green,
// 1 blue) + 16 * its level there (0-255); spotd: x its start, y its extent (depth); z a live shadow's bias, w 1: self-lit polygons take none
layout(set = 0, binding = 3) uniform View { vec4 spot; vec4 spotc; vec4 spotd; vec4 sh[3]; vec4 shsun; vec4 shhow; uvec4 shcells[32]; vec4 shfeet[40]; vec4 mir; vec4 sky[2]; } vw;   // (mir, sky: reflect.glsl)
// live shadows (TECHNICAL 5k): the casters' depth from the sun. sh: view space to
// the map's place and depth; shsun: towards the sun, w metres in a unit; shhow: x strength (0: none in
// this viewport), y the metres its depth spans, z gone at this depth from the eye;
// shcells: 64 x 64 bits, where the map holds anything within the filter's reach.
// SHADOW: 0 not compiled in, 1 on, 2 high
layout(set = 0, binding = 4) uniform sampler2D sunmap;
layout(constant_id = 2) const int SHADOW = 0;
// point lights: per light its view-space place and radius, its colour
layout(set = 0, binding = 2) uniform Lights { vec4 l[512]; } lt;
layout(location = 0) out vec4 o;
// bloom's glow mask (TECHNICAL 5d "Bloom"): how much this pixel glows, in r;
// a the same as o's (translucent polygons blend their glow as their colour).
// g: how much of the ambient occlusion it takes (TECHNICAL 5j): lit polygons, less in fog.
// Written always; kept only when the frame is drawn with bloom or ambient occlusion.
layout(location = 1) out vec4 o_glow;

// REFLECT: the cars' reflections (TECHNICAL 5s; reflect.cpp): 0 not compiled in, 1 on, 2 the
// reflection alone (debug). AROUND: the build for the surroundings' own pass, which
// must not name the picture it draws into
#ifndef AROUND
layout(constant_id = 3) const int REFLECT = 0;
#include "paint.glsl"
#include "reflect.glsl"
#endif
#include "texel.glsl"

// "Enhanced" lighting (TECHNICAL.md 5c): the sun's diffuse light worked out
// per pixel from the interpolated normal (the arcade's way, as MAME draws it,
// is per vertex: i_shade), and the Real3D's specular highlight where the
// polygon asks for one. Returns the light; spec the highlight to add.
// The Real3D's spotlight (TECHNICAL 5d "The spotlight drawn"): an ellipse
// on the screen, 1 at its centre to 0 at its edge (squared), lighting from
// the start depth on, full to start + extent, then falling as
// 1 / (1 + beyond / (1 + extent))^2. Added to a lit polygon's light.
vec3 spotlight() {
    if ((uint(vw.spotc.w + 0.5) & 1u) == 0u || (i_flags & (1u << 28)) == 0u) return vec3(0.0);
    vec2 e = (gl_FragCoord.xy - vw.spot.xy) * vw.spot.zw;
    float lobe = max(1.0 - dot(e, e), 0.0);
    if (lobe <= 0.0 || i_depth < vw.spotd.x || vw.spotd.y == 0.0) return vec3(0.0);
    float ext = abs(vw.spotd.y);
    float beyond = max(i_depth - vw.spotd.x - ext, 0.0);
    float r = 1.0 + beyond / (1.0 + ext);
    return vw.spotc.rgb * (lobe / (r * r));
}

// The spotlight on fog: the fog brighter inside the same ellipse, from the
// start depth on, at any distance (times the fog's own colour)
vec3 spot_on_fog() {
    uint word = uint(vw.spotc.w + 0.5), rgb = (word >> 1) & 7u;
    if (rgb == 0u || i_depth < vw.spotd.x) return vec3(0.0);
    vec2 e = (gl_FragCoord.xy - vw.spot.xy) * vw.spot.zw;
    return vec3(float((rgb >> 2) & 1u), float((rgb >> 1) & 1u), float(rgb & 1u)) * (float(word >> 4) / 255.0 * max(1.0 - dot(e, e), 0.0));
}

// point lights (flame light, TECHNICAL 5d): warm light fading to nothing at
// the radius ((1 - d / r)^2), lighting surfaces facing it (a little wrapped,
// so the rims of what faces away are touched too), and headlights (TECHNICAL 5v). Added to a lit polygon's light.
vec3 point_lights() {
    uint m = i_lights;   // (only lights within reach of the polygon: the walk's mask)
    if (m == 0u || (i_flags & (1u << 28)) == 0u) return vec3(0.0);
    int first = int(pc.lights.x);
    vec3 nrm = normalize(i_normal), sum = vec3(0.0);
    while (m != 0u) {
        int i = findLSB(m);
        m &= m - 1u;
        vec4 p = lt.l[2 * (first + i)], c = lt.l[2 * (first + i) + 1];
        vec3 d = p.xyz - i_vpos;
        float dist = length(d);
        if (dist >= p.w) continue;
        float a = 1.0 - dist / p.w;
        float facing = clamp((dot(nrm, d / max(dist, 1e-4)) + 0.3) / 1.3, 0.0, 1.0);
        if (c.w > 0.0) {   // a headlight: a cone round its way (packed, 12 bits each: scene.h spot_way), full to half way out
            vec2 e = vec2(mod(c.w - 1.0, 4096.0), floor((c.w - 1.0) / 4096.0)) / 2047.5 - 1.0;
            vec3 way = vec3(e, 1.0 - abs(e.x) - abs(e.y));
            if (way.z < 0.0) way.xy = (1.0 - abs(way.yx)) * vec2(way.x < 0.0 ? -1.0 : 1.0, way.y < 0.0 ? -1.0 : 1.0);
            float in_cone = smoothstep(0.82, 0.98, dot(normalize(way), -d / max(dist, 1e-4)));
            sum += c.rgb * (a * in_cone * (0.35 + 0.65 * facing));
            continue;
        }
        sum += c.rgb * (a * a * facing);
    }
    return sum;
}

float light(out float spec) {
    spec = 0.0;
    if (pc.fogp.w < 0.5 || (i_flags & (1u << 24)) == 0u) return i_shade;
    vec3 n = normalize(i_normal);
    float d = dot(n, pc.sun.xyz);
    float l = max(max(d, 0.0) * pc.sun.w * i_probe.x + pc.fogp.z * i_probe.y, 0.0);
    if ((i_flags & (1u << 27)) == 0u) l = min(l, 1.0);   // Step 1.5+: not capped (TECHNICAL 5d)
    if ((i_flags & (1u << 15)) != 0u) {
        float coef = float((i_flags >> 18) & 63u) / 63.0;
        uint shin = (i_flags >> 16) & 3u;
        float s;
        if ((i_flags & (1u << 25)) != 0u) {
            // smooth shading: a power of N.L, steeper with the shininess
            float e = float(8u << shin);
            float k = shin < 2u ? 1.6 : (shin == 2u ? 2.4 : 3.2);
            s = pow(max(d, 0.0), e) * k;
        } else {
            // flat: the sun reflected about the face, against the view axis
            s = max(reflect(-pc.sun.xyz, n).z, 0.0);
        }
        spec = s * coef * pc.sun.w * i_probe.x;
    }
    return l;
}

// Sharp (TECHNICAL.md 5c): close up, where a texel covers several pixels,
// the texture upscaled in the shader (nothing stored: the sheets stay raw)
// by a Catmull-Rom bicubic over the 4x4 texels round uv instead of
// bilinear's 2x2: lettering, numbers and outlines crisper. The result is
// held within the nearest 2x2's range (no dark or bright rings at edges).
// A tap past an edge the polygon does not blend across is clamped to the
// nearer texel's own repeat (as the bilinear's edge rule).
vec4 bicubic(vec2 uv, ivec2 base, ivec2 size, uint page, uint fmt) {
    vec2 st = uv - 0.5;   // texel centres at +0.5
    ivec2 i0 = ivec2(floor(st));
    vec2 f = st - floor(st);
    ivec2 e = ivec2(floor(uv));   // the nearer texel: its repeat
    ivec2 lo0 = e - (e & (size - 1)), hi0 = lo0 + size - 1;
    bvec2 across = bvec2((i_flags & 8192u) != 0u, (i_flags & 16384u) != 0u);
    vec4 wx = vec4(f.x * (-0.5 + f.x * (1.0 - 0.5 * f.x)), 1.0 + f.x * f.x * (-2.5 + 1.5 * f.x),
                   f.x * (0.5 + f.x * (2.0 - 1.5 * f.x)), f.x * f.x * (-0.5 + 0.5 * f.x));
    vec4 wy = vec4(f.y * (-0.5 + f.y * (1.0 - 0.5 * f.y)), 1.0 + f.y * f.y * (-2.5 + 1.5 * f.y),
                   f.y * (0.5 + f.y * (2.0 - 1.5 * f.y)), f.y * f.y * (-0.5 + 0.5 * f.y));
    // the 4 columns and 4 rows, wrapped once each
    bool mu = (i_flags & 2u) != 0u, mv = (i_flags & 4u) != 0u;
    ivec4 xs, ys;
    for (int k = 0; k < 4; k++) {
        ivec2 p = i0 + k - 1;
        if (!across.x) p.x = clamp(p.x, lo0.x, hi0.x);
        if (!across.y) p.y = clamp(p.y, lo0.y, hi0.y);
        xs[k] = base.x + wrap(p.x, size.x, mu);
        ys[k] = base.y + wrap(p.y, size.y, mv);
    }
    vec4 c = vec4(0.0), lo = vec4(1.0), hi = vec4(0.0);
    for (int j = 0; j < 4; j++) {
        vec4 row = vec4(0.0);
        float rw = 0.0;
        for (int i = 0; i < 4; i++) {
            if ((i == 0 || i == 3) && (j == 0 || j == 3)) continue;   // the corners: weights under 0.5%
            vec4 t = decode(texelFetch(sheets, ivec3(xs[i], ys[j], int(page)), 0).r, fmt);
            row += t * wx[i];
            rw += wx[i];
            if ((i == 1 || i == 2) && (j == 1 || j == 2)) { lo = min(lo, t); hi = max(hi, t); }
        }
        c += row / rw * wy[j];   // each row's weights summed to 1 again
    }
    return clamp(c, lo, hi);
}

// The light left right under the casters, whatever the sun: a soft patch over
// each one's foot, fainter the higher it stands (a car in the air)
float shadow_left = 1.0;   // of the sun's shadow here: less where its caster is in the air (SceneShadow::Foot::pale)
float contact_shadow() {
    int n = int(vw.shhow.w);
    float dark = 0.0;
    for (int i = 0; i < n; i++) {
        vec3 d = (i_vpos - vw.shfeet[4 * i].xyz) * vw.shsun.w;   // metres
        vec4 a = vw.shfeet[4 * i + 1], b = vw.shfeet[4 * i + 2];
        float soft = vw.shfeet[4 * i].w, pale = vw.shfeet[4 * i + 3].x;
        if (pale > 0.0) {   // from here towards the sun: through this caster (1.5 m round its foot: its height)?
            vec3 n = cross(a.xyz, b.xyz);
            n *= sign(dot(n, vw.shsun.xyz));
            float below = -dot(d, n);
            vec3 h = d + vw.shsun.xyz * (below / max(dot(n, vw.shsun.xyz), 0.05));
            if (below > 0.3 && all(lessThan(abs(vec2(dot(h, a.xyz), dot(h, b.xyz))), vec2(a.w, b.w) * vw.shsun.w + 1.5))) shadow_left = min(shadow_left, 1.0 - pale);
        }
        vec2 q = (abs(vec2(dot(d, a.xyz), dot(d, b.xyz))) - vec2(a.w, b.w) * vw.shsun.w) / soft;
        if (max(q.x, q.y) > 0.35) continue;
        float up = abs(dot(d, cross(a.xyz, b.xyz))) / soft;
        float edge = length(max(q + 0.45, vec2(0.0)));   // from 0.45 inside the edge to 0.35 outside it
        dark = max(dark, (1.0 - smoothstep(0.0, 0.8, edge)) * (1.0 - smoothstep(0.25, 1.2, up)));
    }
    return 1.0 - fract(vw.shhow.w) * dark * (1.0 - smoothstep(0.75 * vw.shhow.z, vw.shhow.z, i_depth));
}

// The light a live shadow leaves here (1: none), and what is left under a caster. Every texel within the
// filter's reach weighed by its distance (a tent), so an edge is soft and
// moves smoothly; one hidden from the sun by a caster far above it (a bridge
// over this road) does not count.
float sun_shadow() {
    vec3 face = cross(dFdx(i_vpos), dFdy(i_vpos));   // the surface's own way up (before any return: derivatives)
    if (vw.shhow.x <= 0.0 || (i_flags & 128u) != 0u || i_depth >= vw.shhow.z) return 1.0;
    if ((i_flags & (1u << 28)) == 0u) {   // self-lit: a lamp or a sign takes none; a road drawn so (Scud's night) and paint on one (Daytona's start line) do: level as the cars stand
        if (vw.shhow.w < 1.0 || vw.spotd.w > 0.0) return 1.0;
        vec3 up = cross(vw.shfeet[1].xyz, vw.shfeet[2].xyz);
        if (abs(dot(normalize(i_normal), up)) < 0.7) return 1.0;
        // see-through: smoke and spray are cards facing the eye, whatever their normals say
        if ((i_flags & 32u) != 0u && abs(dot(face, up)) < 0.7 * length(face)) return 1.0;
    }
    vec4 p = vec4(i_vpos, 1.0);
    vec3 q = vec3(dot(vw.sh[0], p), dot(vw.sh[1], p), dot(vw.sh[2], p));
    if (any(lessThan(q, vec3(0.0))) || any(greaterThan(q.xy, vec2(1.0)))) return 1.0;
    uvec2 cell = min(uvec2(q.xy * 64.0), uvec2(63u));   // most of the map is empty road
    uint word = cell.y * 2u + (cell.x >> 5);
    if ((vw.shcells[word >> 2][word & 3u] >> (cell.x & 31u) & 1u) == 0u) return 1.0;
    float under = contact_shadow();
    float facing = smoothstep(0.0, 0.25, dot(normalize(i_normal), vw.shsun.xyz));   // what faces away has no sun to lose
    if (facing <= 0.0) return under;
    const int N = SHADOW == 2 ? 4 : 3;   // gathers each way: 2N texels
    float size = float(textureSize(sunmap, 0).x), reach = float(N);
    vec2 st = q.xy * size, c0 = floor(st + 0.5);   // the texel corner nearest: gathers stand on corners
    float sum = 0.0, all = 0.0;
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            vec2 corner = c0 + vec2(float(2 * i - N + 1), float(2 * j - N + 1));
            vec4 d = textureGather(sunmap, corner / size);   // (-,+) (+,+) (+,-) (-,-)
            vec2 a = max(reach - abs(corner - 0.5 - st), 0.0), b = max(reach - abs(corner + 0.5 - st), 0.0);
            vec4 w = vec4(a.x * b.y, b.x * b.y, b.x * a.y, a.x * a.y);
            vec4 over = (q.z - d) * vw.shhow.y;   // metres it stands over this place
            vec4 hit = step(d, vec4(0.99999)) * step(vec4(vw.spotd.z), over) * (1.0 - smoothstep(vec4(5.0), vec4(8.0), over));
            sum += dot(w, hit);
            all += w.x + w.y + w.z + w.w;
        }
    // less where the baked light says there is little sun (Scud's tunnels), and towards its end
    float k = vw.shhow.x * mix(0.4, 1.0, clamp(i_probe.x, 0.0, 1.0)) * facing * (1.0 - smoothstep(0.75 * vw.shhow.z, vw.shhow.z, i_depth));
    return under * (1.0 - k * shadow_left * sum / all);
}

// the texture's colour at one of its levels (0 its full size)
vec4 sampled(vec2 uv, vec2 dx, vec2 dy, ivec2 base, ivec2 size, uint page, uint fmt, int level) {
    if (level > 0) {
        float k = 1.0 / float(1 << level);
        uv *= k; dx *= k; dy *= k;
        base = ivec2(2048, 1024) - (ivec2(2048, 1024) >> level) + (base >> level);
        size >>= level;
    }
    vec4 t = bilinear(uv, base, size, page, fmt);
    // Smooth (TECHNICAL.md 5c): where the pixel covers more than a
    // texel (distant road, fences, crowds), samples spread over
    // its footprint (texel points: together a box filter), colours weighted by alpha; the alpha test keeps the
    // pixel's own sample. Up to 2 texels the bilinear alone: a few points
    // would miss or double a fine pattern's lines (a sign's lamps).
    float lx = length(dx), ly = length(dy);
    if (FILTER >= 1 && max(lx, ly) > (MIPS != 0 ? 2.0 : 1.25)) {
        int nx = clamp(int(ceil(lx)), 1, 8), ny = clamp(int(ceil(ly)), 1, 8);
        while (nx * ny > 16) { if (nx >= ny) nx--; else ny--; }
        vec4 sum = vec4(0.0);
        float asum = 0.0;
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++) {
                vec2 o = dx * ((float(i) + 0.5) / float(nx) - 0.5) + dy * ((float(j) + 0.5) / float(ny) - 0.5);
                vec4 s = fetch(base, size, ivec2(floor(uv + o)), page, fmt);   // a point each: together a box filter
                sum += vec4(s.rgb * s.a, s.a);
                asum += 1.0;
            }
        vec3 avg = sum.a > 0.0 ? sum.rgb / sum.a : t.rgb;
        t = vec4(avg, (i_flags & 8u) != 0u ? t.a : sum.a / asum);
    }
    return t;
}

void main() {
    vec4 c;
    bool translucent = (i_flags & 32u) != 0u;
    float spec;
    vec3 shade = vec3(light(spec));
    vec3 sp = spotlight() + point_lights();
    if (sp != vec3(0.0)) {
        shade += sp;
        if ((i_flags & (1u << 27)) == 0u) shade = min(shade, vec3(1.0));   // Step 1.0 / Daytona's: capped
    }
    if (SHADOW > 0) {
        float s = sun_shadow();
        shade *= s;
        spec *= s;
    }
    if ((i_flags & 1u) != 0u) {
        ivec2 base = ivec2(int(i_tex0 & 63u) * 32, int((i_tex0 >> 6) & 31u) * 32);
        ivec2 size = ivec2(32 << int((i_tex0 >> 11) & 7u), 32 << int((i_tex0 >> 14) & 7u));
        uint fmt = (i_tex0 >> 17) & 7u, page = (i_tex0 >> 20) & 3u;
        vec2 dx = dFdx(i_uv), dy = dFdy(i_uv);
        // the texture's level: the game's own smaller copies of it, by the pixel's short side in
        // texels (a sloping road keeps its detail: the samples go along the long side), never
        // further than the board itself would go (TECHNICAL 5y)
        float level = 0.0;
        if (FILTER >= 1 && MIPS != 0 && i_lod > 0.0) {
            float most = min(log2(i_depth * i_depth / i_lod), float(findMSB(min(size.x, size.y)) - 3));   // (none under 8 texels)
            level = clamp(log2(max(min(length(dx), length(dy)), 1e-6)), 0.0, max(most, 0.0));
        }
        vec4 t = sampled(i_uv, dx, dy, base, size, page, fmt, int(level));
        // (FILTER and MIPS named, so that the arcade filter's build holds one read only: TECHNICAL 5y "Cost")
        if (FILTER >= 1 && MIPS != 0 && fract(level) > 0.0) t = mix(t, sampled(i_uv, dx, dy, base, size, page, fmt, int(level) + 1), fract(level));
        // sharp: wholly bicubic where a texel is 3 pixels or more, back to bilinear at 2 (full size there: level 0)
        float up = FILTER == 2 ? clamp(3.0 - 6.0 * max(length(dx), length(dy)), 0.0, 1.0) : 0.0;
        if (up > 0.0) t = mix(t, bicubic(i_uv, base, size, page, fmt), up);
        // a microtexture (TECHNICAL 5x): nearer than the texture's own size, up to half of
        // a 128 x 128 grain from the other sheet, repeated finer than the texture
        if ((i_tex0 & (1u << 24)) != 0u && i_lod > 0.0) {
            float nearer = log2(i_lod / (i_depth * i_depth));
            if (nearer > 0.0) {
                uint least = (i_tex0 >> 28) & 3u;
                const float finer[4] = float[4](2.0, 4.0, 16.0, 256.0);
                t = mix(t, micro(i_uv * finer[least], (i_tex0 >> 25) & 7u, page ^ 1u, fmt), min(nearer * 0.5 / float(1u << least), 0.5));
            }
        }
        vec3 rgb = (i_flags & (1u << 26)) != 0u ? 1.0 - t.rgb : t.rgb;
        if ((i_flags & 16u) != 0u) rgb *= i_color.rgb;
        rgb *= shade;
        float cover = 1.0;
        if ((i_flags & 8u) != 0u) {   // contour (alpha test)
            if (pc.opt.y > 0.5 && !translucent && (i_flags & (1u << 31)) == 0u) {
                // anti-aliased: the test's edge spread over about a pixel, as
                // the share of the pixel's samples drawn (TECHNICAL.md 5c)
                cover = clamp((t.a - 0.97) / max(fwidth(t.a), 1e-3) + 0.5, 0.0, 1.0);
                if (cover <= 0.0) discard;
            } else if (t.a < 0.97) discard;
        }
        // the texture's alpha counts only when the polygon's translucency mode asks for it
        float ta = ((i_flags & 64u) != 0u) ? t.a : 1.0;
        c = vec4(rgb, translucent ? ta * i_color.a : cover);
    } else {
        c = vec4(i_color.rgb * shade, translucent ? i_color.a : 1.0);
    }
    if (translucent && c.a < 1.0 / 32.0) discard;   // (before the highlight: none where the texture is clear)
    if (spec > 0.0) {
        c.rgb += spec;
        // a highlight shows on glass: a polygon see-through by its own colour,
        // not by its texture's alpha (words on a clear card; TECHNICAL 5c)
        if (translucent && i_color.a < 0.998) c.a = max(c.a, min(spec, 1.0));
    }
    // layer 0's depth-only pipeline: soft textures (fire, spray) count where nearly
    // solid; glass, see-through by its own colour alone, counts whole (but water a game
    // marks, WATER_SURFACE: all that is under it shows)
    if (translucent && ((i_flags & 65u) == 65u || (i_flags & (1u << 30)) != 0u) && DEPTH_ALPHA > 1.0 / 32.0 && c.a < DEPTH_ALPHA) discard;
    // the solid pass: only what its texture alone makes solid, drawn before any glass
    if (translucent && DEPTH_ALPHA > 0.9 && ((i_flags & 65u) != 65u || i_color.a < 0.998 || c.a < DEPTH_ALPHA)) discard;
#ifndef AROUND
    if (REFLECT != 0 && (DEPTH_ALPHA < 0.1 || DEPTH_ALPHA > 0.9)) reflect_paint(c, translucent);   // (in every pass that draws colour)
#endif
    // fog: by the distance along the view axis, scaled by the polygon's light modifier
    float lm = float((i_flags >> 8) & 31u) / 16.0;
    float f = lm * clamp(pc.fogp.y + i_depth * pc.fogp.x, 0.0, 1.0);
    // the glow: self-lit polygons (lamps, flames, signs, tail lights) by how
    // bright they are; lit ones by the light beyond white (the uncapped sun,
    // sparks, flame light, specular glints); less in fog
    float g;
    if ((i_flags & (1u << 28)) == 0u) {
        float y = dot(c.rgb, vec3(0.2126, 0.7152, 0.0722));
        g = smoothstep(pc.lights.z, pc.lights.z + 0.3, y);
    } else {
        float m = max(c.r, max(c.g, c.b));
        g = smoothstep(1.0 + pc.lights.w, 1.0 + pc.lights.w + 0.5, m);
    }
    // ground that may be wet (wet.frag): grey or blue is road, green or warm grass, concrete, sand
    float wet = 0.0;
    if ((i_tex0 & (1u << 23)) != 0u) {
        float hi = max(c.r, c.g);
        wet = (1.0 - f) * (1.0 - smoothstep(0.05, 0.13, (hi - c.b) / max(max(hi, c.b), 0.05)));
    }
    o_glow = vec4(g * (1.0 - f), (i_flags & (1u << 28)) != 0u ? 1.0 - f : 0.0, wet, c.a);
    if (pc.opt.z > 0.0 && (i_flags & (1u << 28)) == 0u) c.rgb *= 1.0 + pc.opt.z * g;   // HDR: lamps, flames, signs
    c = min(c, vec4(vec3(pc.opt.w), 1.0));   // (an 8-bit target stops at 1 by itself; HDR's holds more)
    c.rgb = mix(c.rgb, pc.fog.rgb * (pc.fog.a + spot_on_fog()), f);
    c.rgb = mix(c.rgb, vec3(dot(c.rgb, vec3(0.2126, 0.7152, 0.0722))), pc.opt.x);   // the pause menu: towards grey
    if ((i_flags & (1u << 31)) != 0u) c.a = 0.25;   // under the water: marked for water.frag (its pipeline has no alpha to coverage)
    o = c;
}
