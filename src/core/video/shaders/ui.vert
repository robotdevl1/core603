#version 450
// The front end's 2D: positions in pixels, converted to clip space here.
layout(push_constant) uniform PC { vec2 screen; float time; float pad; vec4 w_top, w_deep, w_shaft, w_line, w_light, w_ripple, w_sway; } pc;
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec4 in_shape;   // half width, half height, corner radius, feather
layout(location = 4) in float in_border; // > 0: an outline this thick
layout(location = 5) in uint in_mode;    // 0 texture, 1 rounded rectangle, 2 background, 4 the title over water
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 color;
layout(location = 2) flat out vec4 shape;
layout(location = 3) flat out float border;
layout(location = 4) flat out uint mode;
void main() {
    gl_Position = vec4(in_pos / pc.screen * 2.0 - 1.0, 0.0, 1.0);
    uv = in_uv;
    color = in_color;
    shape = in_shape;
    border = in_border;
    mode = in_mode;
}
