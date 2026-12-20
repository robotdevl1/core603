#version 450
// Bloom (TECHNICAL 5d "Bloom"): one triangle over the whole target.
layout(location = 0) out vec2 o_uv;
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    o_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
