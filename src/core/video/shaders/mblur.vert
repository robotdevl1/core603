#version 450
// Motion blur (TECHNICAL 5t; mblur.cpp): a moving thing's polygons, placed as model.vert places them.
layout(location = 0) in vec3 pos;
layout(push_constant) uniform PC { vec4 proj; vec4 rect; vec4 back[3]; vec4 size; } pc;   // mblur.frag's
layout(location = 0) out vec3 o_pos;
void main() {
    float w = -pos.z;
    gl_Position = vec4(pos.x * pc.proj.x * 0.5 + pc.proj.z * w, pos.y * pc.proj.y * 0.5 + pc.proj.w * w, abs(pc.size.x), w);
    o_pos = pos;
}
