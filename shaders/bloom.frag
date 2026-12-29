#version 450
layout(set = 0, binding = 0) uniform sampler2D src;
layout(set = 0, binding = 3) uniform sampler2D srcWide;
layout(push_constant) uniform PC {
    vec4 p;
    vec4 q;
} pc;
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(constant_id = 0) const bool kRawReads = false;
const float kHalfMax = 65504.0;
vec3 in_range(vec3 c) { return kRawReads ? c : mix(min(c, vec3(kHalfMax)), vec3(0.0), isnan(c)); }

vec3 blur1d(sampler2D s, float sigma, int radius) {
    vec3 acc = in_range(texture(s, vUV).rgb);
    float wsum = 1.0;
    for (int i = 1; i <= radius; ++i) {
        const float w = exp(-0.5 * float(i * i) / (sigma * sigma));
        acc += (in_range(texture(s, vUV + pc.p.zw * float(i)).rgb) + in_range(texture(s, vUV - pc.p.zw * float(i)).rgb)) * w;
        wsum += 2.0 * w;
    }
    return acc / wsum;
}

void main() {
    if (pc.p.x < 0.5) {
        vec3 c = in_range(texture(src, vUV + pc.p.zw * vec2(-1.0, -1.0)).rgb) + in_range(texture(src, vUV + pc.p.zw * vec2(1.0, -1.0)).rgb) +
                 in_range(texture(src, vUV + pc.p.zw * vec2(-1.0, 1.0)).rgb) + in_range(texture(src, vUV + pc.p.zw * vec2(1.0, 1.0)).rgb);
        c = in_range(max(c * 0.25 * pc.q.z - pc.p.y, vec3(0.0)));
        outColor = vec4(pc.q.w > 0.0 ? min(c, vec3(pc.q.w)) : c, 1.0);
        return;
    }
    vec3 c = blur1d(src, max(pc.q.x, 0.5), int(pc.q.y + 0.5));
    if (pc.p.x > 1.5) c += blur1d(srcWide, max(pc.q.z, 0.5), int(pc.q.w + 0.5)) * pc.p.y;
    outColor = vec4(in_range(c), 1.0);
}
