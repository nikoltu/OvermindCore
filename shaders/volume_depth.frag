#version 450
layout(push_constant) uniform PC { mat4 world; vec4 team; vec4 mat; vec4 anim; vec4 tint; } pc;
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
layout(set = 2, binding = 6) uniform sampler2D sceneDepth;
layout(location = 0) out vec4 outSum;
float view_depth(float z) {
    const float zn = g.creepParams.z, zf = g.creepParams.w;
    return zn * zf / (zf - z * (zf - zn));
}
void main() {
    const bool back = gl_FrontFacing == (pc.mat.w > 0.5);
    const float scene = view_depth(texelFetch(sceneDepth, min(ivec2(gl_FragCoord.xy) * max(1, int(pc.team.y + 0.5)), textureSize(sceneDepth, 0) - 1), 0).r);
    const float way = max(min(view_depth(gl_FragCoord.z), scene) - pc.mat.y, 0.0);
    outSum = back ? vec4(way, 1.0, way, 1.0) : vec4(-way, 0.0, -way, 0.0);
}
