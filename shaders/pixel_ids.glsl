#undef main
#if PIXEL_IDS == 1
layout(location = 12) flat out uint vPixelId;
void main() {
    picture_main();
    vPixelId = uint(gl_InstanceIndex);
}
#else
layout(location = 12) flat in uint vPixelId;
layout(location = 1) out uvec2 outPixelId;
void main() {
    picture_main();
    const uint mode = vPixelId >> 28;
    const vec3 lit = abs(outColor.rgb);
    const float most = max(lit.r, max(lit.g, lit.b));
    const vec3 turned = abs(outColor.rgb - (mode == 4u ? 1.0 : 0.5));
    float share = 1.0;
    if (mode == 1u) share = outColor.a;
    else if (mode == 2u) share = most;
    else if (mode == 3u) share = most * outColor.a;
    else if (mode > 3u) share = max(turned.r, max(turned.g, turned.b));
    if (share < 0.02) discard;
    const uint number = vPixelId & 0xffffffu;
    outPixelId = uvec2(number, mode == 0u ? 0u : number | uint(clamp(share, 0.0, 1.0) * 255.0) << 24);
}
#endif
