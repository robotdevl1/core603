#version 450
// HDR output (TECHNICAL 5m): the finished picture (gamma 2.2, 1.0 the HUD's
// white, lamps and glints past it) as HDR10: linear light in nits, a soft
// shoulder from white up to the peak, BT.2020's primaries, the PQ curve.
// hdr.cpp's hdr10_code is the same sum on the CPU.
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { float white, peak; vec2 unused; } pc;   // nits
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;
void main() {
    vec3 c = pow(max(textureLod(src, i_uv, 0.0).rgb, 0.0), vec3(2.2)) * pc.white;
    float m = max(c.r, max(c.g, c.b));   // the shoulder by the strongest colour: the hue is kept
    if (m > pc.white) {
        float room = max(pc.peak - pc.white, 1.0);
        c *= (pc.white + room * (1.0 - exp(-(m - pc.white) / room))) / m;
    }
    c = vec3(dot(c, vec3(0.627404, 0.329283, 0.043313)), dot(c, vec3(0.069097, 0.919540, 0.011362)), dot(c, vec3(0.016391, 0.088013, 0.895595)));
    vec3 p = pow(c / 10000.0, vec3(0.1593017578125));
    o = vec4(pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), vec3(78.84375)), 1.0);
}
