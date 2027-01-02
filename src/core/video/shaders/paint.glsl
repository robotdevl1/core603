// The clear coat over a car's paint and glass (reflect.glsl).
layout(constant_id = 4) const float COAT_AMOUNT = 1.0;

// seen: the mirrored colour; facing: 1 straight on, 0 at a grazing angle.
// Its light is added, the paint keeps its colour (mixed in, the deep blue sky
// turned red paint pink). Straight on 0.26, about six times a real coat's, or
// it is not seen from the chase camera; at a grazing angle no more than 0.60,
// or the roof is a strip of chrome
void clear_coat(inout vec4 c, bool translucent, vec3 seen, float facing) {
    float grazing = 1.0 - clamp(facing, 0.0, 1.0);
    float k = clamp(COAT_AMOUNT * mix(0.26, 0.60, pow(grazing, 2.0)), 0.0, 1.0);
    float y = dot(seen, vec3(0.2126, 0.7152, 0.0722));
    vec3 seen_c = mix(seen, vec3(y), 0.65) * (0.5 + 1.5 * y);   // (paler, and the bright things more than the dark)
    if (translucent) {   // on glass it covers what is seen through
        float a = c.a + k * (1.0 - c.a);
        c = vec4((c.rgb * c.a * (1.0 - k) + seen_c * k) / max(a, 1e-3), a);
    } else {
        // on paint by the cube of its brightness, and half in the paint's own hue: the
        // mirrored road and plain sky are broad and even, and laid a pale haze over it
        float l = 2.0 * y * y * y;
        vec3 hue = c.rgb / max(max(c.r, max(c.g, c.b)), 0.25);
        seen_c = mix(seen, vec3(y), 0.65) / max(y, 0.05) * l * mix(vec3(1.0), hue, 0.5);
        vec3 paint = c.rgb * (1.0 - 0.6 * k * min(l, 1.0));
        c.rgb = paint + seen_c * k * (1.0 - 0.5 * clamp(paint, 0.0, 1.0));
    }
}
