#version 450
layout(location = 0) flat out vec3 vNoise[16];

float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

void main() {
    for (int i = 0; i < 16; ++i) {
        const float fi = float(i + gl_InstanceIndex);
        const vec3 s = vec3(hash(vec2(fi, 1.0)), hash(vec2(fi, 2.0)), hash(vec2(fi, 3.0))) * 2.0 - 1.0;
        vNoise[i] = normalize(s) * mix(0.25, 1.0, hash(vec2(fi, 4.0)));
    }
    gl_Position = vec4(vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0, 0.0, 1.0);
}
