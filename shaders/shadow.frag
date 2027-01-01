#version 450
#extension GL_GOOGLE_include_directive : require
#include "layer_uv.glsl"
layout(push_constant) uniform PC { mat4 world; vec4 team; vec4 mask; vec4 maskX; vec4 maskO; } pc;
layout(set = 0, binding = 0) uniform sampler2D diffuse;
layout(set = 0, binding = 4) uniform sampler2D alphaMask;
layout(location = 0) in vec2 vUV;
layout(location = 1) in float vVAlpha;
void main() {
    if (vVAlpha <= 1.0 && vVAlpha < 0.9) discard;
    const bool maskCut = pc.mask.x > 1.5;
    if (!maskCut && (pc.team.a <= -1.5 || pc.mask.w < -1.5) && pc.mask.z > 0.0 && texture(diffuse, vUV).a < pc.mask.z) discard;
    if (pc.mask.x > 0.0) {
        vec2 muv = vUV;
        if (pc.maskX.w > 0.5) muv = layer_uv(muv, pc.maskX.xy, pc.maskX.z, pc.maskO.xy);
        if (pc.maskX.w > 2.5 || pc.maskO.z > 0.5) muv.x = clamp(muv.x, 0.0, 1.0);
        if (pc.maskX.w > 2.5 || pc.maskO.w > 0.5) muv.y = clamp(muv.y, 0.0, 1.0);
        vec4 m = texture(alphaMask, muv);
        const float channel = mod(pc.mask.y, 8.0);
        float cov = channel < 1.5 ? m.a : channel < 2.5 ? m.r : channel < 3.5 ? m.g : m.b;
        if (cov < (maskCut ? pc.mask.z : 0.5)) discard;
    }
}
