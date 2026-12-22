#version 450
// Ambient occlusion (TECHNICAL 5j "Ambient occlusion"; ao.cpp): how much of
// the sky a place sees, from the 3D's depth alone, by the horizons found along
// a few lines through the pixel (the horizon-based way of Jimenez and others,
// "Practical Realtime Strategies for Accurate Indirect Occlusion", 2016).
// PASS 0: the depth as distance along the view axis, one sample, at the
//         occlusion's size; 1: the occlusion; 2: its 4x4 noise averaged, not
//         over edges; 3: multiplied onto the picture (blended), at its size.
#ifdef MS
#define TEX sampler2DMS
#else
#define TEX sampler2D
#endif
#if PASS == 0 || PASS == 3
layout(set = 0, binding = 0) uniform TEX depths;    // the 3D's depth: near / w, 0 nothing drawn
#endif
#if PASS == 3
layout(set = 0, binding = 1) uniform TEX masks;     // g: how much of it a polygon takes (model.frag: lit, less in fog)
#endif
#if PASS == 1
layout(set = 0, binding = 2) uniform sampler2D dist;    // pass 0's
#elif PASS == 2
layout(set = 0, binding = 3) uniform sampler2D occl;    // pass 1's: x how open, y 1 / distance
#elif PASS == 3
layout(set = 0, binding = 4) uniform sampler2D occl;    // pass 2's
#endif
layout(push_constant) uniform PC {
    vec4 proj;    // view x, y a unit of distance = (ndc - zw) * xy
    vec4 rect;    // the viewport in the 3D's pixels: place, size
    vec4 look;    // x the radius (units), y its power, z pixels of a unit at distance 1, w the radius in pixels at most
    vec4 size;    // x, y the 3D's size in pixels; z its pixels an occlusion pixel (1, 2); w the near plane
} pc;
layout(constant_id = 0) const int SAMPLES = 1;
layout(constant_id = 1) const int SLICES = 3;
layout(constant_id = 2) const int STEPS = 4;
layout(constant_id = 3) const int SHOW = 0;     // M3_AO_SHOW: every pixel written
layout(location = 0) out vec4 o;
const float PROUD = 0.02;   // units: how far off a surface a thing must be to shade it
const float FAR = 1e6, PI = 3.14159265;

#if PASS == 0
void main() {
    ivec2 p = min(ivec2(gl_FragCoord.xy) * int(pc.size.z), ivec2(pc.size.xy) - 1);
    float d = texelFetch(depths, p, 0).r;
    o = vec4(d > 0.0 ? min(pc.size.w / d, FAR) : FAR);
}

#elif PASS == 1
ivec2 last;
float dist_at(ivec2 p) { return texelFetch(dist, clamp(p, ivec2(0), last), 0).r; }
vec3 place(ivec2 p, float w) {
    vec2 ndc = (vec2(p) * pc.size.z + 0.5 - pc.rect.xy) / pc.rect.zw * 2.0 - 1.0;
    return vec3((ndc - pc.proj.zw) * pc.proj.xy * w, -w);
}
// the step to the neighbour on the pixel's own surface: a plane's 1 / distance
// is linear over the screen, so the side where it changes less
vec3 along(ivec2 p, ivec2 d, float w, vec3 at) {
    float a = dist_at(p - d), b = dist_at(p + d);
    return abs(1.0 / a - 1.0 / w) < abs(1.0 / b - 1.0 / w) ? at - place(p - d, a) : place(p + d, b) - at;
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    last = textureSize(dist, 0) - 1;
    float w = dist_at(p);
    o = vec4(1.0, 1.0 / w, 0.0, 0.0);
    if (w >= FAR) return;
    // the radius on the screen, held there (the cockpit is within 0.4 units of
    // the eye), and so in the world
    float unit = pc.look.z / (w * pc.size.z);
    float r = min(pc.look.x * unit, pc.look.w / pc.size.z);
    float shown = smoothstep(1.5, 4.0, r * pc.size.z);   // far away: under a few pixels, nothing
    if (shown <= 0.0) return;
    float reach = r / unit;
    vec3 at = place(p, w), eye = normalize(-at);
    vec3 n = normalize(cross(along(p, ivec2(1, 0), w, at), along(p, ivec2(0, 1), w, at)));
    if (dot(n, eye) < 0.0) n = -n;
    // 16 turns of the lines, 4 starts along them: a 4x4 pattern (pass 2 averages it)
    float turn = float((((p.x + p.y) & 3) << 2) + (p.x & 3)) / 16.0, start = float((p.y - p.x) & 3) / 4.0 + 0.125;
    vec2 facing = sign(pc.proj.xy);
    float open = 0.0, whole = 0.0;
    for (int s = 0; s < SLICES; s++) {
        float phi = (float(s) + turn) * PI / float(SLICES);
        vec2 line = vec2(cos(phi), sin(phi));
        // the slice: the plane of the eye's direction and the line
        vec3 dir = vec3(line * facing, 0.0);
        vec3 side = dir - eye * dot(dir, eye);
        vec3 axis = normalize(cross(dir, eye));
        vec3 pn = n - axis * dot(n, axis);
        float len = max(length(pn), 1e-4);
        float g = sign(dot(side, pn)) * acos(clamp(dot(pn, eye) / len, -1.0, 1.0));   // the normal's angle in it
        // the horizons: at least the surface's own
        float low0 = cos(g + PI * 0.5), low1 = cos(g - PI * 0.5), h0 = low0, h1 = low1;
        for (int k = 0; k < STEPS; k++) {
            float t = (float(k) + start) / float(STEPS);
            ivec2 d = ivec2(round(line * max(t * t * r, float(k) + 1.0)));
            vec3 a = place(p + d, dist_at(p + d)) - at, b = place(p - d, dist_at(p - d)) - at;
            float la = length(a), lb = length(b);
            a /= max(la, 1e-6); b /= max(lb, 1e-6);
            // less from further away, nothing beyond the radius; and only what
            // stands out of the surface's own plane (a flat road, its pixels
            // rounded, would darken itself), by more than lettering does: the
            // cars' decals are polygons a little off the body
            vec2 part = clamp((1.0 - vec2(la, lb) / reach) * 1.6, 0.0, 1.0) * smoothstep(0.03, 0.15, vec2(dot(a, n), dot(b, n)))
                      * smoothstep(PROUD, 3.0 * PROUD, vec2(dot(a, n) * la, dot(b, n) * lb));
            h0 = max(h0, mix(low0, dot(a, eye), part.x));
            h1 = max(h1, mix(low1, dot(b, eye), part.y));
        }
        // the light between them, weighed by the angle to the normal
        float a0 = acos(clamp(h0, -1.0, 1.0)), a1 = -acos(clamp(h1, -1.0, 1.0));
        float cg = cos(g), sg = sin(g);
        open += len * 0.25 * ((cg + 2.0 * a0 * sg - cos(2.0 * a0 - g)) + (cg + 2.0 * a1 * sg - cos(2.0 * a1 - g)));
        whole += len * (cg + g * sg);   // the same with nothing in the way
    }
    open = clamp(open / max(whole, 1e-4), 0.0, 1.0);   // (so open ground is 1 whatever its lines)
    o.x = mix(1.0, pow(open, pc.look.y), shown);
}

#elif PASS == 2
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec2 c = texelFetch(occl, p, 0).xy, px = 1.0 / vec2(textureSize(occl, 0));
    o = vec4(c, 0.0, 0.0);
    if (c.y <= 2.0 / FAR) return;
    // the 4x4 pixels from p - 2 to p + 1 (each of the pattern's places once),
    // four at a time: a gather's x, y, z, w are at (0, 1), (1, 1), (1, 0), (0, 0)
    vec4 x[4], y[4];
    for (int i = 0; i < 4; i++) {
        vec2 at = (vec2(p) + vec2(i & 1, i >> 1) * 2.0 - 1.0) * px;
        x[i] = textureGather(occl, at, 0);
        y[i] = textureGather(occl, at, 1);
    }
    // the surface's own slope (as pass 1's "along")
    float xa = c.y - y[2].z, xb = y[3].z - c.y, ya = c.y - y[1].x, yb = y[3].x - c.y;
    vec2 slope = vec2(abs(xa) < abs(xb) ? xa : xb, abs(ya) < abs(yb) ? ya : yb);
    float sum = 0.0, ws = 0.0;
    for (int i = 0; i < 4; i++) {
        vec2 d = vec2(i & 1, i >> 1) * 2.0 - 2.0;
        vec4 plane = c.y + slope.x * (d.x + vec4(0, 1, 1, 0)) + slope.y * (d.y + vec4(1, 1, 0, 0));
        vec4 k = clamp(1.5 - abs(y[i] - plane) / (c.y * 0.02), 0.0, 1.0);
        sum += dot(x[i], k); ws += dot(k, vec4(1.0));
    }
    if (ws > 0.0) o.x = sum / ws;
}

#else
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), last = textureSize(occl, 0) - 1;
    int size = int(pc.size.z);
    vec2 v[4];
    float share[4];
    if (size == 1) v[0] = texelFetch(occl, p, 0).xy;
    else {
        ivec2 b = p / size;
        vec2 f = vec2(p - b * size) / float(size);
        for (int i = 0; i < 4; i++) {
            ivec2 d = ivec2(i & 1, i >> 1);
            v[i] = texelFetch(occl, min(b + d, last), 0).xy;
            share[i] = (d.x == 1 ? f.x : 1.0 - f.x) * (d.y == 1 ? f.y : 1.0 - f.y);
        }
    }
    // open all round: nothing to do, and the samples not touched
    if (SHOW == 0 && (size == 1 ? v[0].x > 0.996 : min(min(v[0].x, v[1].x), min(v[2].x, v[3].x)) > 0.996)) discard;
    // each sample's own: an edge pixel holds two surfaces
    float all = 0.0;
    for (int s = 0; s < SAMPLES; s++) {
        float m = texelFetch(masks, p, s).g, near = texelFetch(depths, p, s).r / pc.size.w, a = v[0].x;
        if (near <= 0.0) m = 0.0;
        else if (size != 1) {
            float sum = 0.0, ws = 0.0;
            for (int i = 0; i < 4; i++) {
                float k = (share[i] + 0.02) * (clamp(1.5 - abs(v[i].y - near) / (near * 0.04), 0.0, 1.0) + 1e-4);
                sum += v[i].x * k; ws += k;
            }
            a = sum / ws;
        }
        all += mix(1.0, a, m);
    }
    o = vec4(vec3(all / float(SAMPLES)), 1.0);
}
#endif
