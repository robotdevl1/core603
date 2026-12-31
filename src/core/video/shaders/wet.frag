#version 450
// The wet road (TECHNICAL 5u; wet.cpp): what stands over the ground mirrored
// in it, found in the picture itself by the 3D's depth.
// PASS 0: the depth as distance, one sample, half the size; 1: each ground
//         pixel's mirrored view followed over the screen, at half the size;
//         2: its 4x4 noise averaged, and drawn out up and down as a wet road
//         does; 3: laid onto the picture (blended), at its size.
#if PASS == 0
#ifdef MS
layout(set = 0, binding = 0) uniform sampler2DMS depths;   // the 3D's depth: near / w, 0 nothing drawn
#else
layout(set = 0, binding = 0) uniform sampler2D depths;
#endif
#endif
#if PASS == 1 || PASS == 3
layout(set = 0, binding = 1) uniform sampler2D ground;     // b: how much of it is wet ground (model.frag)
#endif
#if PASS == 1
layout(set = 0, binding = 2) uniform sampler2D picture;    // the opaque polygons so far
layout(set = 0, binding = 3) uniform sampler2D dist;       // pass 0's
#elif PASS == 2
layout(set = 0, binding = 4) uniform sampler2D found;      // pass 1's: rgb what is mirrored (less where it is only wet), a 1 on the ground
#elif PASS == 3
layout(set = 0, binding = 5) uniform sampler2D found;      // pass 2's
#endif
layout(push_constant) uniform PC {
    vec4 proj;      // view x, y a unit of distance = (ndc - zw) * xy
    vec4 rect;      // the viewport in the 3D's pixels: place, size
    vec4 back[3];   // view space -> world: a row for each of x, y, z
    vec4 level;     // the sky off the picture: level with the eye; w units in a metre
    vec4 up;        // straight up; w how wet (0..1)
    vec4 size;      // x, y the 3D's size in pixels, z the near plane, w the longest ray (metres)
} pc;
layout(constant_id = 0) const int SHOW = 0;     // M3_WET_SHOW: 1 the reflection alone, 2 the ground
layout(location = 0) out vec4 o;

const float FAR = 1e6;

#if PASS == 0
void main() {
    float d = texelFetch(depths, min(ivec2(gl_FragCoord.xy) * 2, ivec2(pc.size.xy) - 1), 0).r;
    o = vec4(d > 0.0 ? min(pc.size.z / d, FAR) : FAR);
}

#elif PASS == 1
ivec2 last = ivec2(pc.size.xy) - 1, last2 = textureSize(dist, 0) - 1;
float dist_at(ivec2 h) { return texelFetch(dist, clamp(h, ivec2(0), last2), 0).r; }   // (its own pixels: two of the 3D's)
vec3 place(vec2 at, float w) {
    vec2 ndc = (at - pc.rect.xy) / pc.rect.zw * 2.0 - 1.0;
    return vec3((ndc - pc.proj.zw) * pc.proj.xy * w, -w);
}
vec3 world(vec3 p) { vec4 v = vec4(p, 1.0); return vec3(dot(pc.back[0], v), dot(pc.back[1], v), dot(pc.back[2], v)); }
float hash(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}
// value noise and its slope: x, y the slope, z the value
vec3 noise(vec2 p) {
    vec2 i = floor(p), f = p - i, u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);
    float a = hash(i), b = hash(i + vec2(1, 0)), c = hash(i + vec2(0, 1)), d = hash(i + vec2(1, 1));
    float k = a - b - c + d;
    return vec3(du * vec2(b - a + k * u.y, c - a + k * u.x), a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y);
}
// standing water, 1, or only wet, towards 0: patches some metres wide
float pool(vec2 m) { return smoothstep(0.35, 0.65, 0.65 * noise(m * 0.19).z + 0.35 * noise(m * 0.57 + 17.0).z); }
vec3 along(ivec2 p, ivec2 d, float w, vec3 at) {   // (ao.frag's)
    float a = dist_at(p - d), b = dist_at(p + d);
    return abs(1.0 / a - 1.0 / w) < abs(1.0 / b - 1.0 / w) ? at - place(vec2(p - d) * 2.0 + 0.5, a) : place(vec2(p + d) * 2.0 + 0.5, b) - at;
}
vec3 sky(vec3 dir) { return mix(pc.level.rgb, pc.up.rgb, smoothstep(0.0, 0.7, dot(dir, normalize(pc.back[1].xyz)))); }

void main() {
    o = vec4(0.0);
    ivec2 h = ivec2(gl_FragCoord.xy), p = min(h * 2, last);
    if (texelFetch(ground, p, 0).b < 0.02) return;
    float w = dist_at(h), metre = pc.level.w;
    if (w >= FAR) return;
    vec3 at = place(vec2(p) + 0.5, w), eye = normalize(at), up = normalize(pc.back[1].xyz);
    vec3 n = normalize(cross(along(h, ivec2(1, 0), w, at), along(h, ivec2(0, 1), w, at)));
    if (dot(n, up) < 0.0) n = -n;
    if (dot(n, up) < 0.6) n = up;                  // (an edge)
    // ripples: they stand in the world, and go where they are finer than the pixels
    vec2 m = world(at).xz / metre;
    float far = w / metre, wide = pool(m);
    vec2 slope = vec2(0.0);
    if (far < 60.0) slope = noise(m * 2.3).xy * 0.010 * (1.0 - smoothstep(25.0, 60.0, far));
    if (far < 18.0) slope += noise(m * 9.0 + 5.0).xy * 0.012 * (1.0 - smoothstep(6.0, 18.0, far));
    slope *= mix(1.0, 0.35, wide);
    n = normalize(n - vec3(slope.x * pc.back[0].xyz + slope.y * pc.back[2].xyz) / max(length(pc.back[0].xyz), 1e-6));
    vec3 dir = reflect(eye, n);
    float rise = dot(dir, up);
    if (rise < 0.02) dir = normalize(dir + up * (0.02 - rise));
    // the ray on the screen: its ends, and 1 / distance, straight between them
    float len = pc.size.w * metre;
    if (dir.z > 0.0) len = min(len, 0.9 * w / dir.z);   // (towards the eye)
    vec3 end = at + dir * len;
    float k0 = 1.0 / w, k1 = 1.0 / -end.z;
    vec2 s0 = vec2(p) + 0.5, s1 = pc.rect.xy + ((end.xy * k1 / pc.proj.xy + pc.proj.zw) * 0.5 + 0.5) * pc.rect.zw;
    vec2 d = s1 - s0, lo = pc.rect.xy + 0.5, hi = pc.rect.xy + pc.rect.zw - 0.5;
    vec2 room = mix((lo - s0) / min(d, -1e-4), (hi - s0) / max(d, 1e-4), greaterThan(d, vec2(0.0)));
    float stop = clamp(min(room.x, room.y), 0.0, 1.0);
    const int N = 20;
    float start = (float(((h.x + h.y) & 3) * 4 + (h.x & 3)) + 0.5) / 16.0;
    float t0 = 0.0, seen = -1.0, hit = -1.0;
    for (int i = 0; i < N; i++) {
        float x = (float(i) + start) / float(N), t = stop * mix(x, x * x, 0.6);
        float ray = 1.0 / mix(k0, k1, t), was = 1.0 / mix(k0, k1, t0), there = dist_at(ivec2((s0 + d * t) * 0.5));
        if (there < ray * 0.999) {
            // behind what is drawn there: through its face, or passing further back
            if (there > min(ray, was) - max(0.5 * metre, abs(ray - was) * 1.5)) {
                float a = t0, b = t;
                for (int j = 0; j < 5; j++) {
                    float c = 0.5 * (a + b);
                    if (dist_at(ivec2((s0 + d * c) * 0.5)) < 0.999 / mix(k0, k1, c)) b = c; else a = c;
                }
                hit = b;
                break;
            }
        } else seen = t;
        t0 = t;
    }
    float t = hit >= 0.0 ? hit : seen;
    vec3 c = sky(dir);
    if (t >= 0.0) {
        vec2 to = s0 + d * t;
        vec3 there = texelFetch(picture, clamp(ivec2(to), ivec2(0), last), 0).rgb;
        // towards the picture's edge the sky takes over
        vec2 edge = min(to - lo, hi - to) / pc.rect.zw;
        c = mix(c, there, smoothstep(0.0, 0.06, edge.x) * smoothstep(0.0, 0.10, edge.y));
    }
    c = mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, 0.7);   // (the arcade's skies are very blue)
    o = vec4(c * mix(0.55, 1.0, wide), 1.0);
}

#elif PASS == 2
void main() {
    vec2 px = 1.0 / vec2(textureSize(found, 0));
    vec4 sum = vec4(0.0);
    for (int j = -2; j < 2; j++)
        for (int i = -1; i < 1; i++)
            sum += textureLod(found, (gl_FragCoord.xy + vec2(i, j) * 2.0 + 0.5) * px, 0.0);   // (between four texels each)
    o = sum / 8.0;
}

#else
void main() {
    float wet = texelFetch(ground, ivec2(gl_FragCoord.xy), 0).b * pc.up.w;
    if (SHOW == 2) { o = vec4(vec3(wet), 0.0); return; }
    vec4 f = wet > 0.004 ? textureLod(found, (gl_FragCoord.xy * 0.5) / vec2(textureSize(found, 0)), 0.0) : vec4(0.0);
    if (f.a < 0.05) { if (SHOW == 1) { o = vec4(0.0); return; } discard; }
    vec3 c = f.rgb / f.a;
    if (SHOW == 1) { o = vec4(c, 0.0); return; }
    // more towards a grazing view, and more than water gives, or it is not seen from the chase camera
    vec2 ndc = (gl_FragCoord.xy - pc.rect.xy) / pc.rect.zw * 2.0 - 1.0;
    float g = 1.0 - clamp(-dot(normalize(vec3((ndc - pc.proj.zw) * pc.proj.xy, -1.0)), normalize(pc.back[1].xyz)), 0.0, 1.0);
    float back = mix(0.08, 0.85, g * g * g);
    // the ground darker, as wet ground is, and what it mirrors
    o = vec4(c * back * wet, 1.0 - wet * (1.0 - (1.0 - back) * 0.72));
}
#endif
