// HDR10's code for linear light in nits (TECHNICAL 5m; hdr.frag, crt.frag): a soft
// shoulder from white up to the peak, BT.2020's primaries, the PQ curve.
// hdr.cpp's hdr10_code is the same sum on the CPU.
vec3 hdr10(vec3 c, float white, float peak) {
    float m = max(c.r, max(c.g, c.b));   // the shoulder by the strongest colour: the hue is kept
    if (m > white) {
        float room = max(peak - white, 1.0);
        c *= (white + room * (1.0 - exp(-(m - white) / room))) / m;
    }
    c = vec3(dot(c, vec3(0.627404, 0.329283, 0.043313)), dot(c, vec3(0.069097, 0.919540, 0.011362)), dot(c, vec3(0.016391, 0.088013, 0.895595)));
    vec3 p = pow(c / 10000.0, vec3(0.1593017578125));
    return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), vec3(78.84375));
}
