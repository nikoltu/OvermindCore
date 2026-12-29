mat2 layer_turn(float angle) {
    const float c = cos(angle), s = sin(angle);
    return mat2(c, s, -s, c);
}

vec2 layer_uv(vec2 uv, vec2 tiling, float angle, vec2 shift) {
    return layer_turn(angle) * (uv * tiling) + shift;
}
