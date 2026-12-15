#version 450
layout(set = 0, binding = 1) uniform sampler2D layers[2];
layout(push_constant) uniform PC { vec4 rect; vec4 uvrect; uint index; float desat; } pc;
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o;
layout(location = 1) out vec4 o_glow;   // bloom's glow mask (model.frag): the tile layers never glow
void main() {
    o = texture(layers[pc.index], i_uv);
    o.rgb = mix(o.rgb, vec3(dot(o.rgb, vec3(0.2126, 0.7152, 0.0722))), pc.desat);   // the pause menu: towards grey
    o_glow = vec4(0.0, 0.0, 0.0, o.a);
    if (o.a <= 0.0) discard;
}
