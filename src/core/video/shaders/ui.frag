#version 450
// The front end's 2D: textured quads (text, the logo), rounded rectangles
// with soft edges (panels, shadows, outlines) and the animated background:
// a speedway at dusk drawn from noise. Our own art, made here.
layout(push_constant) uniform PC { vec2 screen; float time; float pad; vec4 w_top, w_deep, w_shaft, w_line, w_light, w_ripple, w_sway; } pc;
layout(set = 0, binding = 0) uniform sampler2D atlas;
layout(set = 0, binding = 1) uniform sampler2DArray title;   // the title picture's layers, front to back
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 color;
layout(location = 2) flat in vec4 shape;
layout(location = 3) flat in float border;
layout(location = 4) flat in uint mode;
layout(location = 0) out vec4 out_color;

// ---- noise
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), u.x),
               mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p, int oct) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < oct; i++) { v += a * noise(p); p = p * 2.03 + vec2(17.1, 9.2); a *= 0.5; }
    return v;
}
float fbm1(float x) { return fbm(vec2(x, 0.37), 5); }

// ---- the scene: a speedway at dusk (y up, 0 at the bottom; x in screen heights)
const float HORIZON = 0.46;

vec3 sky(vec2 p, float aspect) {
    float t = clamp((p.y - HORIZON) / (1.0 - HORIZON), 0.0, 1.0);
    vec3 c = mix(vec3(1.00, 0.55, 0.22), vec3(0.62, 0.24, 0.32), smoothstep(0.0, 0.18, t));
    c = mix(c, vec3(0.16, 0.11, 0.30), smoothstep(0.12, 0.55, t));
    c = mix(c, vec3(0.03, 0.04, 0.12), smoothstep(0.50, 1.0, t));
    // the sun, low and to the left, behind haze
    vec2 sun = vec2(aspect * 0.28, HORIZON + 0.05);
    float d = length((p - sun) * vec2(1.0, 1.6));
    c += vec3(1.0, 0.55, 0.25) * (exp(-d * 4.0) * 0.35 + exp(-d * 30.0) * 0.6);
    // long thin clouds lit from below
    vec2 q = vec2(p.x * 0.9 + pc.time * 0.004, p.y * 14.0);
    float n = fbm(q + vec2(fbm(q * 0.6, 3), 0.0), 5);
    float band = smoothstep(0.05, 0.25, t) * (1.0 - smoothstep(0.55, 0.85, t));
    c = mix(c, mix(vec3(0.30, 0.12, 0.22), vec3(1.0, 0.50, 0.35), exp(-d * 1.5)), smoothstep(0.55, 0.85, n) * band * 0.7);
    // a few stars high up
    vec2 g = p * 140.0;
    float st = hash12(floor(g));
    c += vec3(0.9, 0.9, 1.0) * step(0.997, st) * smoothstep(0.55, 1.0, t) * (0.5 + 0.5 * sin(pc.time * 2.0 + st * 90.0));
    return c;
}

// the grandstands and their light towers along the horizon
vec4 stands(vec2 p, float aspect) {
    float x = p.x;
    float h = 0.045 + 0.025 * smoothstep(0.2, 0.0, abs(fract(x * 0.35) - 0.5)) + 0.008 * fbm1(x * 9.0);
    float top = HORIZON + h;
    if (p.y > top + 0.12) return vec4(0.0);
    float aa = 1.5 / pc.screen.y;
    vec4 r = vec4(0.0);
    float a = smoothstep(top + aa, top - aa, p.y);
    vec3 col = vec3(0.07, 0.06, 0.12);
    // rows of seats catching the light, and camera flashes in the crowd
    float rows = 0.5 + 0.5 * sin((p.y - HORIZON) * 900.0);
    col += vec3(0.10, 0.07, 0.10) * rows * smoothstep(top, HORIZON, p.y);
    vec2 cell = floor(vec2(x * 260.0, p.y * 420.0));
    float fl = hash12(cell + floor(pc.time * 3.0));
    col += vec3(1.0, 0.95, 0.85) * step(0.9985, fl) * 1.5;
    r = mix(r, vec4(col, 1.0), a);
    // light towers: thin poles with a bright head
    float tx = fract(x * 1.6) - 0.5;
    float pole = smoothstep(0.004, 0.0015, abs(tx)) * step(p.y, top + 0.10) * step(top - 0.01, p.y);
    r = mix(r, vec4(0.05, 0.05, 0.09, 1.0), pole);
    float head = exp(-length(vec2(tx * 1.0, p.y - (top + 0.10)) * vec2(1.0, 2.5)) * 90.0);
    r.rgb += vec3(1.0, 0.95, 0.80) * head * 1.2;
    r.a = max(r.a, clamp(head * 1.2, 0.0, 1.0));
    return r;
}

vec3 background(vec2 suv) {
    float aspect = pc.screen.x / pc.screen.y;
    vec2 p = vec2(suv.x * aspect, 1.0 - suv.y);
    float t = pc.time;
    vec3 c;
    if (p.y >= HORIZON) {
        c = sky(p, aspect);
        vec4 s = stands(p, aspect);
        c = mix(c, s.rgb, s.a);
        // banners along the wall in the logo's colours (as the menu's: frontend.cpp ACCENTS)
        float wall = HORIZON + 0.012;
        if (p.y < wall) {
            float k = floor(p.x * 12.0);
            vec3 ban = hash12(vec2(k, 4.0)) > 0.5 ? vec3(1.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
            if (hash12(vec2(k, 9.0)) > 0.7) ban = vec3(0.0, 0.647, 1.0);
            c = mix(c, ban * 0.8, 0.85);
        }
    } else {
        // the track: asphalt in perspective, lines and kerbs coming at the viewer
        float below = HORIZON - p.y;
        float z = 0.06 / max(below, 1e-4);              // distance
        float x = (p.x - aspect * 0.55) * z * 10.0;     // across the track (lanes ~0.9 wide)
        float along = z + t * 9.0;                       // the camera moves forward
        float grain = fbm(vec2(x * 18.0, along * 6.0), 3);
        vec3 asphalt = mix(vec3(0.07, 0.07, 0.09), vec3(0.13, 0.12, 0.14), grain);
        // the dusk sky's glow on the far track
        asphalt += vec3(0.55, 0.25, 0.12) * exp(-below * 14.0) * 0.6;
        c = asphalt;
        float fw = fwidth(x) * 1.5;
        // lane lines: dashed, white
        for (int i = -1; i <= 1; i++) {
            float lx = float(i) * 0.9;
            float line = smoothstep(0.035 + fw, 0.035, abs(x - lx));
            float dash = step(0.45, fract(along * 0.35));
            c = mix(c, vec3(0.85, 0.85, 0.80), line * dash * 0.8);
        }
        // the inside kerb: red and white blocks
        float kx = x + 2.1;
        float kerb = smoothstep(0.16 + fw, 0.16, abs(kx));
        vec3 kc = fract(along * 0.6) < 0.5 ? vec3(0.80, 0.10, 0.08) : vec3(0.90, 0.88, 0.85);
        c = mix(c, kc, kerb);
        // grass beyond it
        c = mix(c, vec3(0.05, 0.10, 0.05), smoothstep(-2.25 + fw, -2.25, x));
        // tail-light streaks racing away along the track
        for (int i = 0; i < 4; i++) {
            float fi = float(i);
            float lane = (hash12(vec2(fi, 1.0)) - 0.5) * 2.0;
            float zc = mod(t * (2.0 + fi * 0.7) + fi * 7.0, 14.0) + 1.0;
            float s = exp(-pow((x - lane) * 6.0, 2.0)) * exp(-pow((z - zc) * 0.7, 2.0) * 4.0);
            c += vec3(1.0, 0.15, 0.05) * s * 1.2;
        }
        // the track's sheen: the sky mirrored faintly
        c += sky(vec2(p.x, HORIZON + below * 0.6), aspect) * 0.08 * exp(-below * 4.0);
    }
    // speed streaks across the whole picture
    float sy = floor(p.y * 90.0);
    float sp = hash12(vec2(sy, 2.0));
    float sx = fract(p.x * 0.4 - t * (0.4 + sp * 0.8) + sp * 10.0);
    c += vec3(1.0, 0.85, 0.65) * step(0.94, sp) * smoothstep(0.0, 0.25, sx) * smoothstep(0.35, 0.25, sx) * 0.12;
    // vignette and a touch of grain (no banding in the gradients)
    float v = length(suv - 0.5);
    c *= 1.0 - 0.5 * pow(v * 1.25, 2.4);
    c += (hash12(gl_FragCoord.xy + fract(pc.time) * 113.0) - 0.5) / 160.0;
    return c;
}

// ---- the water behind a title picture (ui/arcade_look.h TitleWater), seen
// from below: a depth gradient, light shafts from the upper left, the light
// pattern on the surface overhead in perspective, and motes
vec3 light_tap(vec2 uv) {   // uv in tiles; the pattern has a texel of itself round it
    return textureLod(atlas, (pc.w_light.xy + fract(uv) * pc.w_light.z + 0.5) / vec2(textureSize(atlas, 0)), 0.0).rgb;
}
float motes(vec2 p, float cell, float seed, vec2 drift) {   // p in screen heights
    float px = 1.0 / 1080.0;
    p -= drift;
    vec2 g = floor(p / cell), f = p - g * cell;
    vec4 k = fract(hash12(g + seed) * vec4(1.0, 57.3, 113.7, 241.1));   // the mote's own numbers, of one
    vec2 r = k.xy, q = k.zw;
    vec2 at = (0.2 + 0.6 * r + 0.1 * sin(pc.time * pc.w_line.w * (0.2 + 0.3 * q) + 6.2832 * q.yx)) * cell;
    float rad = (1.0 + 2.5 * q.x) * px, d = length(f - at);
    return (0.5 + 0.5 * q.y) * clamp(1.0 - (d - rad * 0.5) / (rad * 0.8 + 0.5 * px), 0.0, 1.0);
}
vec3 title_water(vec2 p, float share) {   // p: 0..1 on the picture, y down
    const float open = share * share * share;   // the pattern and the motes: open water, little on what is only fogged
    const float t = pc.time * pc.w_line.w, aspect = pc.screen.x / pc.screen.y;
    vec3 c = mix(pc.w_deep.rgb, pc.w_top.rgb, pow(1.0 - p.y, 1.6));
    float a = atan((p.x - 0.35) * aspect, p.y + 0.6);
    float s1 = sin(a * 9.0 + 0.45 * sin(t * 0.13)) * 0.5 + 0.5, s2 = sin(a * 17.0 + 2.1 - 0.9 * sin(t * 0.19)) * 0.5 + 0.5;
    s2 *= s2;
    float shafts = 0.6 * s1 * s1 * s1 * s1 * (1.0 + 0.25 * sin(t * 0.37)) + 0.4 * s2 * s2 * s2 * (1.0 + 0.35 * sin(t * 0.53));
    c += shafts * pow(1.0 - p.y, 1.8) * pc.w_shaft.rgb;
    float up = p.y / pc.w_top.w;   // 0 at the top, 1 at the horizon
    if (up < 1.0 && pc.w_light.z > 0.0) {
        float fade = pow(1.0 - up, 1.4) * open, depth = 1.0 / (1.0 - 0.8 * up);
        vec2 uv = vec2(p.x - 0.5, pc.w_shaft.w) * pc.w_deep.w * depth;
        // a row's own depth of the pattern, sampled along it (far off, many texels a pixel: no sparkle)
        float row = 0.8 * depth * depth * pc.w_deep.w * pc.w_shaft.w / (pc.w_top.w * pc.screen.y);
        // the surface: two slow swells bend the pattern while it drifts
        float m = min(pc.w_line.w, 1.0);
        uv += m * (0.035 * sin(uv.yx * vec2(5.1, 4.3) + vec2(0.61, 0.47) * t) + 0.018 * sin(uv.yx * vec2(11.7, 9.1) + vec2(-0.93, 1.13) * t));
        uv += vec2(0.006, 0.014) * t;
        vec3 l;
        if (row * pc.w_light.z < 0.75) l = light_tap(uv);   // near: under a texel a row
        else l = 0.25 * (light_tap(uv - vec2(0.0, 0.375 * row)) + light_tap(uv - vec2(0.0, 0.125 * row))
                       + light_tap(uv + vec2(0.0, 0.125 * row)) + light_tap(uv + vec2(0.0, 0.375 * row)));
        float lit = clamp((dot(l, vec3(1.0 / 3.0)) - 0.55) * 2.2, 0.0, 1.0);
        // the lines brighten and dim in patches as the swells pass
        lit *= 1.0 + 0.35 * m * sin(uv.x * 3.1 + 0.7 * t) * sin(uv.y * 3.7 - 0.5 * t);
        c = mix(c, l, 0.55 * fade) + lit * fade * pc.w_line.rgb;
    }
    vec2 h = vec2(p.x * aspect, p.y);
    if (open > 0.05) c += (motes(h, 0.14, 3.0, vec2(0.0035, -0.0075) * t) + motes(h, 0.135, 57.0, vec2(-0.002, -0.0045) * t)) * 0.235 * open;
    return c + (hash12(gl_FragCoord.xy) - 0.5) / 255.0;   // (no bands in the gradient)
}

// one of the picture's layers, seen through moving water: each in its own time
vec4 title_layer(vec2 p, int i) {
    float ripple = pc.w_ripple[i] * pc.w_line.w, sway = pc.w_sway[i] * pc.w_line.w;
    if (ripple + sway > 0.0) {
        float aspect = pc.screen.x / pc.screen.y, k = float(i), t = pc.time * (1.0 + 0.17 * k);
        vec2 h = vec2(p.x * aspect, p.y);
        vec2 d = vec2(sin(h.y * 19.0 + h.x * 4.0 + 1.31 * t + 2.1 * k) + 0.5 * sin(h.y * 41.0 - h.x * 9.0 - 1.87 * t + 4.4 * k),
                      0.7 * sin(h.x * 15.0 - h.y * 5.0 + 1.07 * t + 3.7 * k)) * ripple;
        float up = clamp(1.0 - p.y, 0.0, 1.0);
        d.x += sway * up * up * (sin(0.83 * t + h.x * 5.0 + 1.3 * k) + 0.4 * sin(1.57 * t - h.x * 11.0));
        p += vec2(d.x / aspect, d.y);
    }
    vec2 e = 0.5 / vec2(textureSize(title, 0).xy);
    return textureLod(title, vec3(clamp(p, e, 1.0 - e), float(i)), 0.0);
}

float round_box(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    if (mode == 0u) {
        out_color = color * texture(atlas, uv);
    } else if (mode == 3u) {   // nearest texel (the game's pixels: our course select, TECHNICAL 15)
        ivec2 ts = textureSize(atlas, 0);
        out_color = color * texelFetch(atlas, clamp(ivec2(uv * vec2(ts)), ivec2(0), ts - 1), 0);
    } else if (mode == 1u) {
        float d = round_box(uv, shape.xy, shape.z);
        if (border > 0.0) d = abs(d + border * 0.5) - border * 0.5;
        float f = max(shape.w, 0.6);
        float a = 1.0 - smoothstep(-f, f, d);
        out_color = vec4(color.rgb, color.a * a);
    } else if (mode == 4u) {   // a split picture: its own colour, and its share of water
        const int layers = int(border + 0.5);
        vec3 c = vec3(0.0);
        float left = 1.0;   // the share still to be filled by what is behind
        for (int i = 0; i < layers && left > 0.002; i++) {
            vec4 pic = title_layer(uv, i);
            c += left * pic.rgb;
            left *= pic.a;
        }
        if (left > 0.002) c += left * title_water(uv, left);
        out_color = vec4(clamp(c, 0.0, 1.0), color.a);
    } else {
        out_color = vec4(background(uv), 1.0) * color;
    }
    out_color = clamp(out_color, 0.0, 1.0);   // never past white (HDR's target would hold it)
}
