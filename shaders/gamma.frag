#version 450
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(push_constant) uniform PC { float power; } pc;
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
void main() {
    outColor = vec4(pow(texture(picture, vUV).rgb, vec3(pc.power)), 1.0);
}
