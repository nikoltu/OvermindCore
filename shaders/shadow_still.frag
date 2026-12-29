#version 450
layout(set = 0, binding = 0) uniform sampler2D kept;
void main() {
    gl_FragDepth = texelFetch(kept, ivec2(gl_FragCoord.xy), 0).r;
}
