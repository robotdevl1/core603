#version 450
// Bloom (TECHNICAL 5d "Bloom"), one pass of the chain by mode:
// 0 prefilter: the picture times its glow mask, at a quarter of its size (4
//   bilinear taps between pixel pairs: the 4x4 pixels under the output pixel);
// 1 down: a level halved (13 taps: the usual "dual filter" weights);
// 2 up: the smaller level spread (3x3 tent), added to this one (blend ONE/ONE);
// 3 composite: the top level over the picture (one bilinear tap: it is
//   smooth already), times strength (added).
// texel: 1 / the size of the source being read.
layout(set = 0, binding = 0) uniform sampler2D src;
layout(set = 0, binding = 1) uniform sampler2D glow;
layout(push_constant) uniform PC { vec2 texel; float strength; uint mode; } pc;
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;

vec3 s(vec2 d) { return texture(src, i_uv + d * pc.texel).rgb; }

vec3 tent() {
    return (s(vec2(-1, -1)) + s(vec2(1, -1)) + s(vec2(-1, 1)) + s(vec2(1, 1))
          + 2.0 * (s(vec2(0, -1)) + s(vec2(-1, 0)) + s(vec2(1, 0)) + s(vec2(0, 1)))
          + 4.0 * s(vec2(0, 0))) / 16.0;
}

void main() {
    vec3 c;
    if (pc.mode == 0u) {
        c = vec3(0.0);
        for (int i = 0; i < 4; i++) {
            vec2 uv = i_uv + vec2((i & 1) != 0 ? 1.0 : -1.0, (i & 2) != 0 ? 1.0 : -1.0) * pc.texel;   // (texel: the picture's)
            c += min(texture(src, uv).rgb, 1.0) * texture(glow, uv).r;   // (HDR's picture goes past 1: the glow as without it)
        }
        c *= 0.25;
    } else if (pc.mode == 1u) {
        vec3 a = s(vec2(-2, 2)), b = s(vec2(0, 2)), cc = s(vec2(2, 2));
        vec3 d = s(vec2(-2, 0)), e = s(vec2(0, 0)), f = s(vec2(2, 0));
        vec3 g = s(vec2(-2, -2)), h = s(vec2(0, -2)), i = s(vec2(2, -2));
        vec3 j = s(vec2(-1, 1)), k = s(vec2(1, 1)), l = s(vec2(-1, -1)), m = s(vec2(1, -1));
        c = e * 0.125 + (a + cc + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
    } else if (pc.mode == 2u) {
        c = tent() * pc.strength;
    } else {
        c = texture(src, i_uv).rgb * pc.strength;
    }
    o = vec4(c, 0.0);
}
