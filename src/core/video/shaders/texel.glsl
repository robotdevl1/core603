// The Real3D's texels: the raw 16-bit sheets decoded, wrapped and filtered
// (model.frag, water.frag). The including shader declares `sheets` and `i_flags`.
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

// a microtexture's bilinear filter at uv (its texels): number n of the eight 128 x 128
// ones in the sheet's top left corner (two across: 0, 1 down the left, 2, 3 beside them,
// 4-7 the same below), always repeated
vec4 micro(vec2 uv, uint n, uint page, uint fmt) {
    ivec2 base = ivec2(int((n >> 1) & 1u), int((n & 1u) + ((n >> 2) & 1u) * 2u)) * 128;
    vec2 st = uv - 0.5;
    ivec2 a = ivec2(floor(st)) & 127, b = (a + 1) & 127;
    vec2 f = st - floor(st);
    vec4 t00 = decode(texelFetch(sheets, ivec3(base + a, int(page)), 0).r, fmt);
    vec4 t10 = decode(texelFetch(sheets, ivec3(base + ivec2(b.x, a.y), int(page)), 0).r, fmt);
    vec4 t01 = decode(texelFetch(sheets, ivec3(base + ivec2(a.x, b.y), int(page)), 0).r, fmt);
    vec4 t11 = decode(texelFetch(sheets, ivec3(base + b, int(page)), 0).r, fmt);
    return mix(mix(t00, t10, f.x), mix(t01, t11, f.x), f.y);
}
