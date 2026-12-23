#version 450
#extension GL_GOOGLE_include_directive : require
// The CRT look (TECHNICAL 5p): the finished picture with a tube's scanlines and,
// at style 2, its colour stripes. Both are waves about 1 in linear light, so the
// picture's mean brightness stays, but for what white cuts off. Our own sums.
#include "hdr10.glsl"
layout(constant_id = 0) const bool HDR = false;   // the target takes HDR10's code
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { float white, peak, lines, style; } pc;   // nits; lines down the picture; 1 scanlines, 2 the stripes too
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;
const float PI = 3.14159265;
void main() {
    vec3 c = pow(max(textureLod(src, i_uv, 0.0).rgb, 0.0), vec3(2.2));
    float m = min(max(c.r, max(c.g, c.b)), 1.0);
    // the beam: brightest in a line's middle, wider (the gaps shallower) where it is
    // strong; the wave's mean over the pixel's height, not its value at one point
    float px = abs(dFdy(i_uv.y)), f = px * pc.lines;
    float beam = 1.0 - mix(0.75, 0.35, sqrt(m)) * sin(PI * f) / (PI * f) * cos(2.0 * PI * i_uv.y * pc.lines);
    if (!HDR) beam = min(beam, 1.0 / max(m, 1e-4));   // no further than white: the hue is kept
    c *= beam;
    if (pc.style > 1.5) {   // the stripes: red, green, blue across, each a pixel wide (two at 4K)
        float wide = max(floor(1.0 / (px * 1080.0) + 0.5), 1.0);
        int k = int(mod(floor(gl_FragCoord.x / wide), 3.0));
        float s = mix(0.3, 0.15, m);
        vec3 mask = vec3(1.0 - s);
        mask[k] = 1.0 + 2.0 * s;
        c *= mask;
    }
    o = vec4(HDR ? hdr10(c * pc.white, pc.white, pc.peak) : pow(min(c, 1.0), vec3(1.0 / 2.2)), 1.0);
}
