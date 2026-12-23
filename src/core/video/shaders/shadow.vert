#version 450
// The live shadows' map (TECHNICAL 5k; shadow.cpp): the casters' polygons seen
// from the sun, depth only. m: view space to the map's place (0..1) and depth.
layout(location = 0) in vec3 pos;
layout(push_constant) uniform PC { vec4 m[3]; } pc;
void main() {
    vec4 p = vec4(pos, 1.0);
    gl_Position = vec4(dot(pc.m[0], p) * 2.0 - 1.0, dot(pc.m[1], p) * 2.0 - 1.0, dot(pc.m[2], p), 1.0);
}
