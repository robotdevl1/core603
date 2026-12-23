#version 450
layout(set = 0, binding = 1) uniform sampler2D layers[2];
layout(push_constant) uniform PC { vec4 rect; vec4 uvrect; uint index; float desat; vec4 fog; vec4 spot; vec4 spotc; } pc;
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;
layout(location = 1) out vec4 o_glow;   // bloom's glow mask (model.frag): the tile layers never glow
void main() {
    if (pc.index == 2u) {   // scroll fog (TECHNICAL 5 "Scroll fog"): its colour, and the spotlight's ellipse in it
        vec2 e = (gl_FragCoord.xy - pc.spot.xy) * pc.spot.zw;
        o = vec4(pc.fog.rgb + pc.spotc.rgb * max(1.0 - dot(e, e), 0.0), pc.fog.a);
    } else o = texture(layers[pc.index], i_uv);
    o.rgb = mix(o.rgb, vec3(dot(o.rgb, vec3(0.2126, 0.7152, 0.0722))), pc.desat);   // the pause menu: towards grey
    o = clamp(o, 0.0, 1.0);   // never past white (HDR's target would hold it)
    o_glow = vec4(0.0, 0.0, 0.0, o.a);
    if (o.a <= 0.0) discard;
}
