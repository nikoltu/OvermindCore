#version 450
#ifdef PIXEL_IDS
#extension GL_GOOGLE_include_directive : require
#endif
layout(push_constant) uniform PC { mat4 mvp; } pc;
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec4 inFog;
layout(location = 4) in vec4 inTile;
layout(location = 5) in vec2 inDTile;
layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec4 vFog;
layout(location = 3) out vec4 vMaskUV;
void main() {
    gl_Position = pc.mvp * vec4(inPos, 1.0);
    vUV = inUV * inDTile;
    vMaskUV = vec4(inUV * inTile.xy, inUV * inTile.zw);
    vColor = inColor;
    vFog = inFog;
}
#ifdef PIXEL_IDS
#include "pixel_ids.glsl"
#endif
