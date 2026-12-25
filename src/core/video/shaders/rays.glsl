// Reflections in the cars' paint and glass by ray queries (model.frag's RAYS
// build; rays.cpp). The world stands in view space, as i_vpos does.
layout(set = 1, binding = 0) uniform accelerationStructureEXT world;
layout(set = 1, binding = 1) readonly buffer RayVerts { uint w[]; } rv;   // SceneVertex: 15 words
layout(constant_id = 3) const float RAY_AMOUNT = 1.0;
layout(constant_id = 4) const int RAY_SHOW = 0;
layout(constant_id = 5) const int RAY_COUNT = 4;   // rays a pixel, spread over what it covers

float rv_f(uint v, uint at) { return uintBitsToFloat(rv.w[v * 15u + at]); }

// a met triangle's colour before its light: its texel (bilinear) in its polygon's colour, as main draws it
vec4 ray_texel(uint v, vec3 b) {
    uint col = rv.w[v * 15u + 6u], tex = rv.w[v * 15u + 7u];
    tx_flags = rv.w[v * 15u + 8u];
    vec4 pc4 = unpackUnorm4x8(col);
    if ((tx_flags & 1u) == 0u) return vec4(pc4.rgb, 1.0);
    vec2 uv = b.x * vec2(rv_f(v, 3u), rv_f(v, 4u)) + b.y * vec2(rv_f(v + 1u, 3u), rv_f(v + 1u, 4u)) + b.z * vec2(rv_f(v + 2u, 3u), rv_f(v + 2u, 4u));
    vec4 t = bilinear(uv, ivec2(int(tex & 63u) * 32, int((tex >> 6) & 31u) * 32), ivec2(32 << int((tex >> 11) & 7u), 32 << int((tex >> 14) & 7u)),
                      (tex >> 20) & 3u, (tex >> 17) & 7u);
    if ((tx_flags & (1u << 26)) != 0u) t.rgb = 1.0 - t.rgb;
    if ((tx_flags & 16u) != 0u) t.rgb *= pc4.rgb;
    return t;
}

// what a ray meets, as the arcade lights it (per vertex); a 0: nothing
// (from t0 on: a body's own seams and folds lie nearer)
vec4 ray_look(vec3 o, vec3 d, float t0) {
    rayQueryEXT q;
    rayQueryInitializeEXT(q, world, gl_RayFlagsNoneEXT, 0xff, o, t0, d, 20000.0);
    while (rayQueryProceedEXT(q)) {
        if (rayQueryGetIntersectionTypeEXT(q, false) != gl_RayQueryCandidateIntersectionTriangleEXT) continue;
        vec2 b = rayQueryGetIntersectionBarycentricsEXT(q, false);
        uint v = 3u * uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false) + rayQueryGetIntersectionInstanceCustomIndexEXT(q, false));
        if (ray_texel(v, vec3(1.0 - b.x - b.y, b)).a >= 0.97) rayQueryConfirmIntersectionEXT(q);
    }
    if (rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionTriangleEXT) return vec4(0.0);
    vec2 b2 = rayQueryGetIntersectionBarycentricsEXT(q, true);
    vec3 b = vec3(1.0 - b2.x - b2.y, b2);
    uint v = 3u * uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
    if (rayQueryGetIntersectionGeometryIndexEXT(q, true) == 1) v += 3u * uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true));
    vec3 c = ray_texel(v, b).rgb * dot(b, vec3(rv_f(v, 5u), rv_f(v + 1u, 5u), rv_f(v + 2u, 5u)));
    return vec4(min(c, vec3(1.0)), 1.0);
}

void reflections(inout vec4 c, bool translucent) {
    bool shiny = (i_flags & (1u << 15)) != 0u;
    if (RAY_SHOW == 2) { c.rgb = (i_flags & 128u) == 0u ? c.rgb * 0.2 : shiny ? vec3(float((i_flags >> 18) & 63u) / 63.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0); return; }
    // (only cars: the live shadows' casters)
    if ((i_flags & 128u) == 0u || !shiny) { if (RAY_SHOW == 1) c.rgb *= 0.2; return; }
    vec3 view = normalize(i_vpos), n = normalize(i_normal);
    vec3 face = normalize(cross(dFdx(i_vpos), dFdy(i_vpos)));
    if (dot(face, view) > 0.0) face = -face;
    if (dot(n, view) > 0.0) n = normalize(n - 1.01 * dot(n, view) * view);
    vec3 r0 = reflect(view, n);
    vec3 rx = dFdx(r0), ry = dFdy(r0), px = dFdx(i_vpos), py = dFdy(i_vpos);
    // (a jump between two polygons is no footprint)
    rx *= min(1.0, 0.3 / max(length(rx), 1e-5)); ry *= min(1.0, 0.3 / max(length(ry), 1e-5));
    vec4 seen = vec4(0.0);
    for (int i = 0; i < RAY_COUNT; i++) {
        vec2 at = RAY_COUNT == 1 ? vec2(0.0) : vec2((float(i) + 0.5) / float(RAY_COUNT) - 0.5, fract(float(i) * 0.618034 + 0.25) - 0.5);
        vec3 r = normalize(r0 + rx * at.x + ry * at.y);
        float into = dot(r, face);
        if (into < 0.02) r = normalize(r + (0.02 - into) * face);   // never into the body
        vec4 one = ray_look(i_vpos + px * at.x + py * at.y + face * 0.02, r, 0.25);
        if (one.a == 0.0) one = ray_look(vec3(0.0), vec3(r.xy, -abs(r.z)), 8.0);   // behind the eye nothing was sent: what is ahead, in its place
        if (one.a == 0.0) one.rgb = mix(vec3(0.75, 0.85, 1.0), vec3(0.12, 0.3, 0.85), clamp(-r.y, 0.0, 1.0));   // (a plain sky: a stand-in)
        seen += one / float(RAY_COUNT);
    }
    if (RAY_SHOW == 1) { c = vec4(seen.rgb, 1.0); return; }
    // a clear coat over the paint: its light is added, the paint keeps its colour (mixed in, the deep
    // blue sky turned red paint pink). Straight on 0.26, about six times a real coat's, or it is not
    // seen from the chase camera; at a grazing angle no more than 0.60, or the roof is a strip of chrome
    float grazing = 1.0 - clamp(-dot(view, n), 0.0, 1.0);
    float k = clamp(RAY_AMOUNT * mix(0.26, 0.60, pow(grazing, 2.0)), 0.0, 1.0);
    float y = dot(seen.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 seen_c = mix(seen.rgb, vec3(y), 0.65) * (0.5 + 1.5 * y);   // (paler, and the bright things more than the dark)
    if (translucent) {   // on glass it covers what is seen through
        float a = c.a + k * (1.0 - c.a);
        c = vec4((c.rgb * c.a * (1.0 - k) + seen_c * k) / max(a, 1e-3), a);
    } else {
        vec3 paint = c.rgb * (1.0 - 0.6 * k);
        c.rgb = paint + seen_c * k * (1.0 - 0.5 * clamp(paint, 0.0, 1.0));
    }
}
