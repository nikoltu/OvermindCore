#version 450
#extension GL_GOOGLE_include_directive : require
#include "layer_uv.glsl"
layout(push_constant) uniform PC { mat4 world; vec4 team; vec4 mat; vec4 anim; vec4 tint; } pc;
layout(set = 0, binding = 0) uniform sampler2D diffuse;
layout(set = 2, binding = 0) uniform Globals {
    mat4 viewProj;
    mat4 lightVP;
    vec4 shadowParams;
    vec4 eyePos;
    vec4 lightDir;
    vec4 terrainExtent;
    vec4 rigAmbient;
    vec4 rigDir[3];
    vec4 rigColor[3];
    vec4 rigParams;
    vec4 fogExtent;
    vec4 lightPos[64];
    vec4 lightCol[64];
    vec4 lightMeta;
    vec4 screen;
    vec4 shadowExtra;
    vec4 heightFog;
    vec4 heightFogColor;
    vec4 creepParams;
    vec4 terrainColorize;
    vec4 terrainColorize2;
    vec4 keySpec;
} g;
layout(set = 2, binding = 2) uniform sampler2D fogMap;
layout(std430, set = 2, binding = 3) readonly buffer InstRows { vec4 rows[]; };
layout(set = 2, binding = 6) uniform sampler2D sceneDepth;
layout(set = 3, binding = 0) uniform sampler2D volumeSum;
layout(location = 1) in vec2 vUVIn;
layout(location = 3) in vec3 vWorldPos;
layout(location = 0) out vec4 outColor;
vec3 to_gamma(vec3 c) {
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(hi, lo, vec3(lessThanEqual(c, vec3(0.0031308))));
}
float view_depth(float z) {
    const float zn = g.creepParams.z, zf = g.creepParams.w;
    return zn * zf / (zf - z * (zf - zn));
}
float height_fog_f(vec3 p) {
    if (g.heightFog.w < 0.5) return 0.0;
    if (g.heightFog.w > 1.5) {
        const vec3 vv = p - g.eyePos.xyz;
        const float dist = length(vv);
        float fi = g.heightFog.x * dist * exp((g.heightFog.z - g.eyePos.z) * g.heightFog.y);
        if (abs(vv.z) > 0.01) {
            const float fT = clamp(g.heightFog.y * vv.z, -80.0, 80.0);
            fi = fT == 0.0 ? 0.0 : fi * (1.0 - exp(-fT)) / fT;
        }
        return clamp(fi, 0.0, 1.0);
    }
    float depth = max(g.heightFog.z + g.heightFog.y - p.z, 0.0);
    return clamp(1.0 - exp(-g.heightFog.x * depth), 0.0, 1.0);
}
void main() {
    if (gl_FrontFacing != (pc.mat.w > 0.5)) discard;
    const vec4 sum = texelFetch(volumeSum, ivec2(gl_FragCoord.xy) / max(1, int(pc.team.y + 0.5)), 0);
    const vec2 own = pc.mat.z > 0.5 ? sum.zw : sum.xy;
    const float strength = clamp(max(0.0, own.x * pc.mat.x), 0.0, 1.0);
    if (strength <= 0.0) discard;
    const float share = own.y < 1.5 ? strength : 1.0 - pow(1.0 - strength, 1.0 / own.y);
    const int row = (int(pc.tint.w + 0.5) & 0xffff) * 32;
    const vec2 tiling = rows[row + 3].xy == vec2(0.0) ? vec2(1.0) : rows[row + 3].xy;
    vec3 colour = texture(diffuse, layer_uv(vUVIn, tiling, rows[row].z, vec2(0.0)) + pc.anim.xy).rgb;
    if (g.keySpec.w > 0.5) colour = to_gamma(colour);
    colour *= pc.tint.rgb;
    const float less = floor(pc.anim.w / 1000.0);
    const float times = pc.anim.w - less * 1000.0;
    colour = less > 0.5 ? clamp(colour * times + vec3(less * 0.01), 0.0, 1.0) : colour * times;
    const float scene = view_depth(texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r);
    const vec3 p = mix(g.eyePos.xyz, vWorldPos, min(1.0, scene / max(view_depth(gl_FragCoord.z), 1e-4)));
    if (g.heightFog.w > 0.5) colour = mix(colour, g.heightFogColor.rgb, height_fog_f(p));
    if (g.fogExtent.z > 0.5) colour *= 1.0 - texture(fogMap, p.xy / g.fogExtent.xy).r;
    outColor = vec4(colour, share * pc.team.x);
}
#ifdef PIXEL_IDS
#include "pixel_ids.glsl"
#endif
