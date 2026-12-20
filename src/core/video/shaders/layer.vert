#version 450
// A textured rectangle (the tile generator's layers, or the final picture).
layout(push_constant) uniform PC { vec4 rect; vec4 uvrect; uint index; float desat; } pc;
layout(location = 0) out vec2 o_uv;
void main() {
    vec2 c = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1));
    gl_Position = vec4(mix(pc.rect.xy, pc.rect.zw, c), 0.0, 1.0);
    o_uv = mix(pc.uvrect.xy, pc.uvrect.zw, c);
}
