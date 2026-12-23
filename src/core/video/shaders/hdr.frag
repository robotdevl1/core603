#version 450
#extension GL_GOOGLE_include_directive : require
// HDR output (TECHNICAL 5m): the finished picture (gamma 2.2, 1.0 the HUD's
// white, lamps and glints past it) as HDR10 (hdr10.glsl).
#include "hdr10.glsl"
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { float white, peak; vec2 unused; } pc;   // nits
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;
void main() {
    o = vec4(hdr10(pow(max(textureLod(src, i_uv, 0.0).rgb, 0.0), vec3(2.2)) * pc.white, pc.white, pc.peak), 1.0);
}
