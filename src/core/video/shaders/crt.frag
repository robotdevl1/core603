#version 450
#extension GL_GOOGLE_include_directive : require
// The CRT look (TECHNICAL 5p): the finished picture with a tube's scanlines, its
// colour mask and its curve. Lines and mask are waves about 1 in linear light, so
// the picture's mean brightness stays, but for what white cuts off. Our own sums;
// the numbers of each look: crt.cpp's crt_look.
#include "hdr10.glsl"
layout(constant_id = 0) const bool HDR = false;   // the target takes HDR10's code
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC {
    float white, peak;               // nits
    float lines;                     // down the picture
    float mask;                      // 0 none, 1 stripes, 2 slots
    float gap_dark, gap_bright;      // how deep the gaps are where the picture is dark, bright
    float mask_dark, mask_bright;    // the mask's likewise
    float curve_x, curve_y;          // how far the sides, the top and bottom bow
    float rows;                      // 1: the picture has a row a line
} pc;
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;
const float PI = 3.14159265;
float over(float f) { return sin(PI * f) / (PI * f); }   // a wave's mean over a pixel f of its length high
void main() {
    vec2 uv = i_uv;
    float glass = 1.0;
    if (pc.curve_x + pc.curve_y > 0.0) {   // the curve, most at the edges; the corners round, past them black
        vec2 p = i_uv * 2.0 - 1.0;
        p *= 1.0 + vec2(pc.curve_x * p.y * p.y, pc.curve_y * p.x * p.x);
        uv = p * 0.5 + 0.5;
        float shape = abs(dFdy(i_uv.y) / dFdx(i_uv.x));   // width / height
        vec2 q = vec2(abs(p.x) * shape, abs(p.y)) - vec2(shape, 1.0) + 0.06;
        float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - 0.06;
        glass = 1.0 - smoothstep(-0.006, 0.0, d);
    }
    float px = abs(dFdy(uv.y)), f = px * pc.lines, at = uv.y * pc.lines;
    if (pc.rows > 0.5) {   // each line its own row of the picture, blended only close to the next
        float t = 2.0 * fract(at) - 1.0;
        uv.y = (floor(at) + 0.5 + 0.5 * t * t * t * t * sign(t)) / pc.lines;
    }
    vec3 c = pow(max(textureLod(src, uv, 0.0).rgb, 0.0), vec3(2.2));
    float m = min(max(c.r, max(c.g, c.b)), 1.0);
    // the beam: brightest in a line's middle, wider (the gaps shallower) where it is
    // strong; the wave's mean over the pixel's height, not its value at one point.
    // Past 0.75 a second wave narrows the line (at 4/3 all but black between)
    float a = mix(pc.gap_dark, pc.gap_bright, sqrt(m)), b = max(a - 0.75, 0.0) * 0.571;
    float beam = 1.0 - a * over(f) * cos(2.0 * PI * at);
    if (b > 0.0) beam += b * over(2.0 * f) * cos(4.0 * PI * at);
    if (!HDR) beam = min(beam, 1.0 / max(m, 1e-4));   // no further than white: the hue is kept
    c *= beam;
    if (pc.mask > 0.5) {   // the mask: red, green, blue across, each a pixel wide (two at 4K)
        float wide = max(floor(1.0 / (abs(dFdy(i_uv.y)) * 1080.0) + 0.5), 1.0);
        float col = floor(gl_FragCoord.x / wide);
        int k = int(mod(col, 3.0));
        float s = mix(pc.mask_dark, pc.mask_bright, m);
        vec3 mask = vec3(1.0 - s);
        mask[k] = 1.0 + 2.0 * s;
        if (pc.mask > 1.5) {   // slots: a bar across each triad every sixth row, every other triad's half way
            float row = floor(gl_FragCoord.y / wide) + 3.0 * mod(floor(col / 3.0), 2.0);
            mask *= mod(row, 6.0) < 1.0 ? 1.0 - s : 1.0 + 0.2 * s;
        }
        c *= mask;
    }
    c *= glass;
    o = vec4(HDR ? hdr10(c * pc.white, pc.white, pc.peak) : pow(min(c, 1.0), vec3(1.0 / 2.2)), 1.0);
}
