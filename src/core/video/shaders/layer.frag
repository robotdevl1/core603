#version 450
layout(set = 0, binding = 1) uniform sampler2D layers[2];
layout(push_constant) uniform PC { vec4 rect; vec4 uvrect; uint index; float desat; vec4 fog; vec4 spot; vec4 spotc; } pc;
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;
layout(location = 1) out vec4 o_glow;   // bloom's glow mask (model.frag): the tile layers never glow
// a picture of over a tenth fewer lines than the layer's 384 (Resolution 240p): the mean over the
// pixel, 4x4 places in it; one alone drops rows out of the letters (TECHNICAL 5p)
vec4 reduced(vec2 size) {
    vec2 step_uv = size * 0.25;
    vec4 sum = vec4(0.0);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            vec4 t = textureLod(layers[pc.index], i_uv + (vec2(x, y) - 1.5) * step_uv, 0.0);
            sum += vec4(t.rgb * t.a, t.a);
        }
    return sum.a > 0.0 ? vec4(sum.rgb / sum.a, sum.a / 16.0) : vec4(0.0);
}
void main() {
    if (pc.index == 2u) {   // scroll fog (TECHNICAL 5 "Scroll fog"): its colour, and the spotlight's ellipse in it
        vec2 e = (gl_FragCoord.xy - pc.spot.xy) * pc.spot.zw;
        o = vec4(pc.fog.rgb + pc.spotc.rgb * max(1.0 - dot(e, e), 0.0), pc.fog.a);
    } else {
        vec2 size = vec2(dFdx(i_uv.x), dFdy(i_uv.y));
        o = abs(size.y) * float(textureSize(layers[pc.index], 0).y) > 1.1 ? reduced(size) : texture(layers[pc.index], i_uv);
    }
    o.rgb = mix(o.rgb, vec3(dot(o.rgb, vec3(0.2126, 0.7152, 0.0722))), pc.desat);   // the pause menu: towards grey
    o = clamp(o, 0.0, 1.0);   // never past white (HDR's target would hold it)
    o_glow = vec4(0.0, 0.0, 0.0, o.a);
    if (o.a <= 0.0) discard;
}
