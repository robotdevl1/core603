// Reflections in the cars' paint and glass (reflect.cpp): the way the mirrored
// view goes, looked up in a small picture of the surroundings without the cars.
layout(set = 0, binding = 5) uniform sampler2D around;

// where that way lies in the picture (0..1 within it; view space; as if all of it
// were far off). Behind the eye nothing was sent: what is ahead, in its place
vec2 around_at(vec3 r) {
    vec2 n = r.xy * vw.mir.xy * 0.5 / max(abs(r.z), 0.05) + vw.mir.zw;
    return n * 0.5 + 0.5;
}

void reflect_paint(inout vec4 c, bool translucent) {
    // (only what the game marks, its cars, where it asks for a highlight)
    if (vw.mir.x == 0.0 || (i_tex0 & (1u << 22)) == 0u || (i_flags & (1u << 15)) == 0u) return;
    vec3 view = normalize(i_vpos), n = normalize(i_normal);
    if (dot(n, view) > 0.0) n = normalize(n - 1.01 * dot(n, view) * view);
    vec3 r = reflect(view, n);
    vec2 at = around_at(r);
    vec2 past = max(max(-at, at - 1.0), 0.0);   // how far outside the picture
    // four looks over what the pixel covers, at least about a texel apart:
    // small things do not flicker, the picture's own texels do not show
    // (and more the further outside it: its edge alone would be drawn out into stripes)
    vec2 d = clamp(max(fwidth(at), 0.3 * past.yx), 1.5 / vec2(textureSize(around, 0)), vec2(0.12)) * 0.5;
    at = clamp(at, 0.0, 1.0);
    vec4 seen = 0.25 * (textureLod(around, at + vec2(d.x, 0.4 * d.y), 0.0) + textureLod(around, at + vec2(-0.4 * d.x, d.y), 0.0) +
                        textureLod(around, at + vec2(-d.x, -0.4 * d.y), 0.0) + textureLod(around, at + vec2(0.4 * d.x, -d.y), 0.0));
    // over its top edge the sky, whatever stands at the edge
    seen *= 1.0 - smoothstep(0.0, 0.5, at.y > 0.0 ? 0.0 : past.y);
    seen.rgb += (1.0 - seen.a) * mix(vw.sky[0].rgb, vw.sky[1].rgb, clamp(-r.y, 0.0, 1.0));   // (a plain sky: a stand-in; Scene::reflect_sky)
    if (REFLECT == 2) { c = vec4(seen.rgb, 1.0); return; }
    clear_coat(c, translucent, seen.rgb, -dot(view, n));
}
