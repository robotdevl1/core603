#version 450
// The 3D's own resolution (TECHNICAL 5i): the 3D's picture brought to the
// output's size, bloom's glow added in the same step.
// mode 0, enlarged: Catmull-Rom over the 4x4 nearest pixels (5 bilinear
// taps, the corners left out), held between the taps' least and most, so
// no bright or dark lines beside an edge;
// mode 1, reduced: 4 bilinear taps over the output pixel's own area (at
// twice the size: the mean of its 2x2 pixels);
// mode 2, the same size (motion blur without a resolution of its own): as it is.
// mode 3, the HUD's 3D drawn apart (VkRenderer::hud_over): its colour, and in alpha the share of
// the picture behind that shows (the pipeline's blending).
layout(set = 0, binding = 0) uniform sampler2D src;
layout(set = 0, binding = 1) uniform sampler2D glow;   // bloom's top level (strength 0: not used)
layout(push_constant) uniform PC { vec2 texel; float strength; uint mode; } pc;   // texel: 1 / src's size
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;

vec3 enlarged() {
    vec2 p = i_uv / pc.texel, c = floor(p - 0.5) + 0.5, f = p - c;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;
    vec2 t0 = (c - 1.0) * pc.texel, t3 = (c + 2.0) * pc.texel, t12 = (c + w2 / w12) * pc.texel;
    vec3 m = textureLod(src, t12, 0.0).rgb;
    vec3 u = textureLod(src, vec2(t12.x, t0.y), 0.0).rgb, d = textureLod(src, vec2(t12.x, t3.y), 0.0).rgb;
    vec3 l = textureLod(src, vec2(t0.x, t12.y), 0.0).rgb, r = textureLod(src, vec2(t3.x, t12.y), 0.0).rgb;
    float wm = w12.x * w12.y, wu = w12.x * w0.y, wd = w12.x * w3.y, wl = w0.x * w12.y, wr = w3.x * w12.y;
    vec3 s = (m * wm + u * wu + d * wd + l * wl + r * wr) / (wm + wu + wd + wl + wr);
    return clamp(s, min(m, min(min(u, d), min(l, r))), max(m, max(max(u, d), max(l, r))));
}

vec3 reduced() {
    vec2 d = vec2(dFdx(i_uv.x), dFdy(i_uv.y)) * 0.25;   // (a quarter of the output's pixel)
    return 0.25 * (textureLod(src, i_uv + d, 0.0).rgb + textureLod(src, i_uv - d, 0.0).rgb
                 + textureLod(src, i_uv + vec2(d.x, -d.y), 0.0).rgb + textureLod(src, i_uv + vec2(-d.x, d.y), 0.0).rgb);
}

void main() {
    if (pc.mode == 3u) { o = texelFetch(src, ivec2(gl_FragCoord.xy), 0); return; }
    vec3 c = pc.mode == 2u ? texelFetch(src, ivec2(gl_FragCoord.xy), 0).rgb : pc.mode == 0u ? enlarged() : reduced();
    if (pc.strength > 0.0) c += textureLod(glow, i_uv, 0.0).rgb * pc.strength;
    o = vec4(c, 1.0);
}
