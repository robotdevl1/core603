#version 450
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
layout(location = 7) in vec2 i_probe;   // light along the track: the sun's and ambient's scales (TECHNICAL 5d)
// opt: x how far the picture goes towards grey (0..1: the pause menu's race under it;
// the texture filter is FILTER below: 0 the arcade's bilinear, 1 smooth: the pixel's footprint,
// 2 sharp: smooth, and close textures upscaled by a bicubic filter),
// y 1: anti-aliased with alpha to coverage (opaque polygons' alpha test),
// z, w the spotlight's start and extent (depth); spot: its ellipse's centre
// (output pixels) and 1 / radii; spotc: its colour, w 1 when on, + 2 * its
// colour on fog (0-7: 4 red, 2 green, 1 blue) + 16 * its level there (0-255)
// lights: x the viewport's first point light, y the eye's height in an off-centre frustum (model.vert),
// z, w bloom's glow thresholds: self-lit colour (luma), lit light above 1 (TECHNICAL 5d "Bloom")
// the texture filter fixed when the pipelines are made: only
// that filter's code is compiled in (the smooth and sharp filters' code made
// the Adreno 630 take 1.6-3 times as long with the arcade filter; TECHNICAL 17 "Phase 5c")
layout(constant_id = 0) const int FILTER = 0;
// a depth-only pass's least alpha for a translucent texel to count (1/32 as
// drawn; layer 0's nearest: its nearly solid texels, TECHNICAL 5
// "Translucency layers: layer 0 too")
layout(constant_id = 1) const float DEPTH_ALPHA = 1.0 / 32.0;
layout(push_constant) uniform PC { vec4 proj; vec4 fog; vec4 fogp; vec4 sun; vec4 opt; vec4 spot; vec4 spotc; vec4 lights; } pc;
// point lights: per light its view-space place and radius, its colour
layout(set = 0, binding = 2) uniform Lights { vec4 l[512]; } lt;
layout(location = 0) out vec4 o;
// bloom's glow mask (TECHNICAL 5d "Bloom"): how much this pixel glows, in r;
// a the same as o's (translucent polygons blend their glow as their colour).
// Written always; kept only when the frame is drawn with bloom.
layout(location = 1) out vec4 o_glow;

vec4 decode(uint t, uint fmt) {
    // 4-bit formats 1-4: one byte of the texel, a luminance nibble and an
    // alpha nibble (1 low byte L/A, 2 low byte A/L, 3 high byte L/A, 4 high
    // byte A/L, low nibble first). With contour (alpha test, flag 8) only the
    // luminance nibble counts and 15 is see-through: the 8-bit decal sheets
    // pack a different picture in each nibble, so the "alpha" nibble is
    // another decal's (the AI cars' liveries came out scrambled).
    if (fmt >= 1u && fmt <= 4u) {
        uint sh = (fmt - 1u) * 4u, l4 = (t >> sh) & 15u;
        float l = float(l4) / 15.0;
        if ((i_flags & 8u) != 0u) return vec4(l, l, l, l4 == 15u ? 0.0 : 1.0);
        uint ash = (fmt == 1u || fmt == 3u) ? sh + 4u : sh - 4u;
        return vec4(l, l, l, float((t >> ash) & 15u) / 15.0);
    }
    switch (fmt) {
    case 0u: return vec4(float((t >> 10) & 31u), float((t >> 5) & 31u), float(t & 31u), 31.0 * float(1u - ((t >> 15) & 1u))) / 31.0;
    case 5u: { float l = float(t & 255u) / 255.0; return vec4(l, l, l, 1.0); }
    case 6u: { float l = float((t >> 8) & 255u) / 255.0; return vec4(l, l, l, 1.0); }
    default: return vec4(float((t >> 12) & 15u), float((t >> 8) & 15u), float((t >> 4) & 15u), float(t & 15u)) / 15.0;
    }
}

int wrap(int i, int size, bool mirror) {
    if (mirror) {
        int m = i & (2 * size - 1);
        return m < size ? m : 2 * size - 1 - m;
    }
    return i & (size - 1);
}

vec4 fetch(ivec2 base, ivec2 size, ivec2 p, uint page, uint fmt) {
    bool mu = (i_flags & 2u) != 0u, mv = (i_flags & 4u) != 0u;
    ivec2 q = ivec2(wrap(p.x, size.x, mu), wrap(p.y, size.y, mv));
    return decode(texelFetch(sheets, ivec3(base + q, int(page)), 0).r, fmt);
}

// a filter pair that straddles the texture's edge (the first texel the
// last of one repeat): blended across only when the polygon allows it
// (flags 13/14); else the nearer of the two alone (the pixel's own side)
void edge(inout int i0, out int i1, inout float f, int size, bool across) {
    i1 = i0 + 1;
    if (across || (i0 & (size - 1)) != size - 1) return;
    if (f >= 0.5) i0 = i1; else i1 = i0;
    f = 0.0;
}

// "Enhanced" lighting (TECHNICAL.md 5c): the sun's diffuse light worked out
// per pixel from the interpolated normal (the arcade's way, as MAME draws it,
// is per vertex: i_shade), and the Real3D's specular highlight where the
// polygon asks for one. Returns the light; spec the highlight to add.
// The Real3D's spotlight (TECHNICAL 5d "The spotlight drawn"): an ellipse
// on the screen, 1 at its centre to 0 at its edge (squared), lighting from
// the start depth on, full to start + extent, then falling as
// 1 / (1 + beyond / (1 + extent))^2. Added to a lit polygon's light.
vec3 spotlight() {
    if ((uint(pc.spotc.w + 0.5) & 1u) == 0u || (i_flags & (1u << 28)) == 0u) return vec3(0.0);
    vec2 e = (gl_FragCoord.xy - pc.spot.xy) * pc.spot.zw;
    float lobe = max(1.0 - dot(e, e), 0.0);
    if (lobe <= 0.0 || i_depth < pc.opt.z || pc.opt.w == 0.0) return vec3(0.0);
    float ext = abs(pc.opt.w);
    float beyond = max(i_depth - pc.opt.z - ext, 0.0);
    float r = 1.0 + beyond / (1.0 + ext);
    return pc.spotc.rgb * (lobe / (r * r));
}

// The spotlight on fog: the fog brighter inside the same ellipse, from the
// start depth on, at any distance (times the fog's own colour)
vec3 spot_on_fog() {
    uint word = uint(pc.spotc.w + 0.5), rgb = (word >> 1) & 7u;
    if (rgb == 0u || i_depth < pc.opt.z) return vec3(0.0);
    vec2 e = (gl_FragCoord.xy - pc.spot.xy) * pc.spot.zw;
    return vec3(float((rgb >> 2) & 1u), float((rgb >> 1) & 1u), float(rgb & 1u)) * (float(word >> 4) / 255.0 * max(1.0 - dot(e, e), 0.0));
}

// point lights (flame light, TECHNICAL 5d): warm light fading to nothing at
// the radius ((1 - d / r)^2), lighting surfaces facing it (a little wrapped,
// so the rims of what faces away are touched too). Added to a lit polygon's light.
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

// the texture's bilinear filter at uv (texels)
vec4 bilinear(vec2 uv, ivec2 base, ivec2 size, uint page, uint fmt) {
    vec2 st = uv - 0.5;   // texel centres at +0.5
    ivec2 i0 = ivec2(floor(st));
    vec2 f = st - floor(st);
    int x0 = i0.x, y0 = i0.y, x1, y1;
    edge(x0, x1, f.x, size.x, (i_flags & 8192u) != 0u);
    edge(y0, y1, f.y, size.y, (i_flags & 16384u) != 0u);
    i0 = ivec2(x0, y0);
    vec4 t00 = fetch(base, size, i0, page, fmt);
    vec4 t10 = fetch(base, size, ivec2(x1, i0.y), page, fmt);
    vec4 t01 = fetch(base, size, ivec2(i0.x, y1), page, fmt);
    vec4 t11 = fetch(base, size, ivec2(x1, y1), page, fmt);
    return mix(mix(t00, t10, f.x), mix(t01, t11, f.x), f.y);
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
    if ((i_flags & 1u) != 0u) {
        ivec2 base = ivec2(int(i_tex0 & 63u) * 32, int((i_tex0 >> 6) & 31u) * 32);
        ivec2 size = ivec2(32 << int((i_tex0 >> 11) & 7u), 32 << int((i_tex0 >> 14) & 7u));
        uint fmt = (i_tex0 >> 17) & 7u, page = (i_tex0 >> 20) & 3u;
        vec4 t = bilinear(i_uv, base, size, page, fmt);
        // Smooth (TECHNICAL.md 5c): where the pixel covers more than a
        // texel (distant road, fences, crowds), samples spread over
        // its footprint (texel points: together a box filter), colours weighted by alpha; the alpha test keeps the
        // pixel's own sample. The textures' raw formats rule out mipmaps.
        vec2 dx = dFdx(i_uv), dy = dFdy(i_uv);
        float lx = length(dx), ly = length(dy);
        // sharp: wholly bicubic where a texel is 3 pixels or more, back to bilinear at 2
        float up = FILTER == 2 ? clamp(3.0 - 6.0 * max(lx, ly), 0.0, 1.0) : 0.0;
        if (up > 0.0) t = mix(t, bicubic(i_uv, base, size, page, fmt), up);
        if (FILTER >= 1 && max(lx, ly) > 1.25) {
            int nx = clamp(int(ceil(lx)), 1, 8), ny = clamp(int(ceil(ly)), 1, 8);
            while (nx * ny > 16) { if (nx >= ny) nx--; else ny--; }
            vec4 sum = vec4(0.0);
            float asum = 0.0;
            for (int j = 0; j < ny; j++)
                for (int i = 0; i < nx; i++) {
                    vec2 o = dx * ((float(i) + 0.5) / float(nx) - 0.5) + dy * ((float(j) + 0.5) / float(ny) - 0.5);
                    vec4 s = fetch(base, size, ivec2(floor(i_uv + o)), page, fmt);   // a point each: together a box filter
                    sum += vec4(s.rgb * s.a, s.a);
                    asum += 1.0;
                }
            vec3 avg = sum.a > 0.0 ? sum.rgb / sum.a : t.rgb;
            t = vec4(avg, (i_flags & 8u) != 0u ? t.a : sum.a / asum);
        }
        vec3 rgb = (i_flags & (1u << 26)) != 0u ? 1.0 - t.rgb : t.rgb;
        if ((i_flags & 16u) != 0u) rgb *= i_color.rgb;
        rgb *= shade;
        float cover = 1.0;
        if ((i_flags & 8u) != 0u) {   // contour (alpha test)
            if (pc.opt.y > 0.5 && !translucent) {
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
    if (spec > 0.0) {
        c.rgb += spec;
        if (translucent) c.a = max(c.a, min(spec, 1.0));   // a highlight shows on glass
    }
    if (translucent && c.a < 1.0 / 32.0) discard;
    if (translucent && DEPTH_ALPHA > 1.0 / 32.0 && c.a < DEPTH_ALPHA) discard;   // (layer 0's depth-only pipeline)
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
    o_glow = vec4(g * (1.0 - f), 0.0, 0.0, c.a);
    c.rgb = mix(c.rgb, pc.fog.rgb * (pc.fog.a + spot_on_fog()), f);
    c.rgb = mix(c.rgb, vec3(dot(c.rgb, vec3(0.2126, 0.7152, 0.0722))), pc.opt.x);   // the pause menu: towards grey
    o = c;
}
