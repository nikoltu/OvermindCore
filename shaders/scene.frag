#version 450
#extension GL_GOOGLE_include_directive : require
#include "layer_uv.glsl"
layout(push_constant) uniform PC { mat4 world; vec4 team; vec4 mat; int row; } pc;
layout(set = 0, binding = 0) uniform sampler2D diffuse;
layout(set = 0, binding = 1) uniform sampler2D normalMap;
layout(set = 0, binding = 2) uniform sampler2D emissive;
layout(set = 0, binding = 3) uniform sampler2D specular;
layout(set = 0, binding = 4) uniform sampler2D alphaMask;
layout(set = 0, binding = 5) uniform sampler2D envMap;
layout(set = 0, binding = 6) uniform sampler2D envMask;
#ifndef NO_AO_LAYER
layout(set = 0, binding = 8) uniform sampler2D aoMap;
#endif
layout(set = 0, binding = 9) uniform sampler2D alphaMask2;
layout(set = 0, binding = 10) uniform sampler2D emissive2;
layout(set = 0, binding = 7) uniform sampler2D decalTex;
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
    vec4 lightSpot[64];
    vec4 lightCone[64];
    vec4 terrainHeight[8];
    vec4 rigSpec[3];
    mat4 lampVP[4];
    vec4 lampLight;
    vec4 lampMeta;
    uvec4 lampKinds;
    uvec4 lampShade;
} g;
layout(set = 2, binding = 8) uniform sampler2DShadow lampMap;

float lamp_shadow(int light, vec3 p, vec3 toLight) {
    const int cnt = int(g.lampMeta.x + 0.5);
    for (int k = 0; k < cnt; ++k) {
        if (int(g.lampLight[k] + 0.5) != light) continue;
        const vec4 c = g.lampVP[k] * vec4(p + toLight * g.lampMeta.z * g.lightPos[light].w, 1.0);
        if (c.w <= 0.0) return 1.0;
        const vec3 ndc = c.xyz / c.w;
        const vec2 uv = ndc.xy * 0.5 + 0.5;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return 1.0;
        const float t = g.lampMeta.y;
        const vec2 at = clamp(uv, vec2(2.5 * t), vec2(1.0 - 2.5 * t));
        const vec2 corner = vec2(float(k & 1), float(k >> 1));
        float lit = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) lit += textureLod(lampMap, vec3((corner + at + vec2(x, y) * t * 1.5) * 0.5, min(ndc.z, 1.0)), 0.0);
        return lit / 9.0;
    }
    return 1.0;
}

float basis_turn(vec3 dp1, vec3 dp2, vec3 N) {
    return fract(g.shadowExtra.y) < 0.1 && dot(cross(dp1, dp2), N) < 0.0 ? -1.0 : 1.0;
}

vec4 normal_of(vec4 s) {
    if (s.z == 0.0) {
        const vec2 xy = s.xy * 2.0 - 1.0;
        s.z = sqrt(max(1.0 - dot(xy, xy), 0.0)) * 0.5 + 0.5;
    }
    return s;
}

vec3 to_gamma(vec3 c) {
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(hi, lo, vec3(lessThanEqual(c, vec3(0.0031308))));
}

uvec2 gLights = uvec2(0u);
vec3 gLampShaded = vec3(0.0);
vec3 gLampAll = vec3(0.0);

vec3 point_lights(vec3 p, vec3 n, float ao) {
    vec3 c = vec3(0.0);
    uvec2 left = gLights;
    while ((left.x | left.y) != 0u) {
        const int i = left.x != 0u ? findLSB(left.x) : 32 + findLSB(left.y);
        if (left.x != 0u) left.x &= left.x - 1u; else left.y &= left.y - 1u;
        vec3 d = g.lightPos[i].xyz - p;
        const float reach = max(max(g.lightPos[i].w, g.lightCol[i].w + 1e-3), 1e-3) * 1.0001;
        if (dot(d, d) > reach * reach) continue;
        float dist = length(d);
        float att = 1.0 - smoothstep(g.lightCol[i].w, max(g.lightPos[i].w, g.lightCol[i].w + 1e-3), dist);
        if (g.lightMeta.y > 0.5) { float q = clamp(1.0 - dist / max(g.lightPos[i].w, 1e-3), 0.0, 1.0); att = g.lightMeta.y > 1.5 ? q * q : q; }
        if (g.keySpec.w > 0.5) {
            const float far = max(g.lightPos[i].w, 1e-3);
            const float q = clamp((1.0 - dist / far) * far / max(far - g.lightCol[i].w, 1e-3), 0.0, 1.0);
            att = q * q;
        }
        if (g.lightCone[i].y > 0.5) {
            const float cone = clamp((dot(-d / max(dist, 1e-4), g.lightSpot[i].xyz) - g.lightSpot[i].w) * g.lightCone[i].x, 0.0, 1.0);
            att *= cone * cone;
        }
        if (att <= 0.0) continue;
        if (g.lampMeta.x > 0.5) att *= lamp_shadow(i, p, d / max(dist, 1e-4));
        vec3 here = g.lightCol[i].rgb * att * max(dot(n, d / max(dist, 1e-4)), 0.0);
        if (((i < 32 ? g.lampShade.x : g.lampShade.y) >> (i & 31) & 1u) != 0u) {
            here *= ao;
            gLampShaded += here;
        }
        c += here;
        gLampAll += here;
    }
    return c;
}

vec3 point_spec(vec3 p, vec3 n, vec3 v, float gloss) {
    vec3 c = vec3(0.0);
    uvec2 left = gLights;
    while ((left.x | left.y) != 0u) {
        const int i = left.x != 0u ? findLSB(left.x) : 32 + findLSB(left.y);
        if (left.x != 0u) left.x &= left.x - 1u; else left.y &= left.y - 1u;
        vec3 d = g.lightPos[i].xyz - p;
        const float far = max(g.lightPos[i].w, 1e-3);
        const float reach = far * 1.0001;
        if (dot(d, d) > reach * reach) continue;
        const float dist = length(d);
        const float q = clamp((1.0 - dist / far) * far / max(far - g.lightCol[i].w, 1e-3), 0.0, 1.0);
        float att = q * q;
        d /= max(dist, 1e-4);
        if (g.lightCone[i].y > 0.5) {
            const float cone = clamp((dot(-d, g.lightSpot[i].xyz) - g.lightSpot[i].w) * g.lightCone[i].x, 0.0, 1.0);
            att *= cone * cone;
        }
        if (att <= 0.0 || dot(n, d) <= 0.0) continue;
        vec3 col = g.lightCol[i].rgb * max(g.lightMeta.w, 0.0);
        if (g.lightCone[i].w > 0.5) {
            const float pk = g.lightCone[i].w - 1.0;
            col = vec3(mod(pk, 256.0), mod(floor(pk / 256.0), 256.0), floor(pk / 65536.0)) / 255.0 * g.lightCone[i].z;
        }
        if (g.lampMeta.x > 0.5) att *= lamp_shadow(i, p, d);
        c += col * att * pow(max(dot(n, normalize(d + v)), 0.0), gloss);
    }
    return c;
}

bool gDblLambert = false;
bool gGroundBake = false;
float heeds(int i, float ao) { return g.rigColor[i].w > 1.5 ? 1.0 : (g.rigColor[i].w > 0.5 || i > 0) ? ao : 1.0; }
vec3 rig_shade(vec3 n, float shF, float ao) {
    if (g.keySpec.w > 0.5) {
        vec3 s = g.rigAmbient.rgb * g.rigParams.y * ao;
        for (int i = 0; i < 3; ++i) {
            if (g.rigDir[i].w < 0.5) continue;
            const float nl = dot(n, -g.rigDir[i].xyz);
            const bool bakeLit = gGroundBake && g.lightDir.w > 0.5 && (int(fract(g.lightDir.w) * 8.0 + 0.5) & 4) == 0;
            s += g.rigColor[i].rgb * (bakeLit ? g.terrainColorize.x : gGroundBake ? 1.0 : g.rigParams.z) *
                 clamp((floor(g.lightDir.w) > 1.5 || gDblLambert || bakeLit) ? 2.0 * nl - 1.0 : nl, 0.0, 1.0) * (i == 0 ? shF * heeds(0, ao) : heeds(i, ao));
        }
        return s;
    }
    vec3 c = g.rigAmbient.rgb;
    for (int i = 0; i < 3; ++i) {
        if (g.rigDir[i].w < 0.5) continue;
        c += g.rigColor[i].rgb * max(dot(n, -g.rigDir[i].xyz), 0.0);
    }
    return c * mix(g.rigParams.x, 1.0, shF);
}
layout(set = 2, binding = 1) uniform sampler2DShadow shadowMap;
layout(set = 2, binding = 2) uniform sampler2D fogMap;
struct FxRec { vec4 head; vec4 p0; vec4 p1; vec4 uv; vec4 teamEmissive; vec4 maskX; vec4 mask2X; vec4 mask2Lv; vec4 fresD; vec4 fresM; vec4 fresM2; vec4 fresS; vec4 fresE; vec4 fresEM; vec4 maskO; vec4 emis2; vec4 emis2T; vec4 emisUV; vec4 cloak; vec4 fresE2; vec4 cloakE; vec4 cloakM; vec4 cloakUV; vec4 cloakB; vec4 cloakBUV; vec4 cloakA; vec4 cloakAUV; vec4 cloakEnv; vec4 cloakEnvF; vec4 uvClamp; vec4 cloakEF; vec4 mask2O; };
layout(std430, set = 2, binding = 3) readonly buffer InstFx { FxRec fx[]; };
layout(std430, set = 2, binding = 3) readonly buffer InstRows { vec4 rows[]; };
vec4 gAnim, gTint;
int rows_from() { return int(fx[0].mask2O.w + 0.5) * 32; }
uvec2 light_list(int at) {
    const int cnt = int(g.lightMeta.x + 0.5);
    const uvec2 all = uvec2(cnt >= 32 ? 0xffffffffu : (1u << cnt) - 1u, cnt >= 64 ? 0xffffffffu : cnt > 32 ? (1u << (cnt - 32)) - 1u : 0u);
    if (at == 0) return all;
    const uvec4 r = uvec4(rows[rows_from() + at]);
    return all & uvec2(r.x | (r.y << 16), r.z | (r.w << 16));
}
layout(constant_id = 1) const bool kNoFx = false;
layout(constant_id = 2) const bool kPlain = false;
layout(constant_id = 3) const bool kOneSided = false;
layout(set = 2, binding = 4) uniform sampler2D sceneCopy;
layout(set = 2, binding = 5) uniform sampler2D creepMap;
layout(set = 2, binding = 6) uniform sampler2D sceneDepth;
layout(set = 2, binding = 7) uniform sampler2D cloakTile;
const int FX_CLOAK = 1, FX_DISSOLVE = 2, FX_GROUNDCLIP = 3, FX_HIGHLIGHT = 4, FX_FLASH = 5, FX_WATER = 6, FX_CREEP = 7;
float fx_hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUVIn;
layout(location = 2) in vec4 vLightPos;
layout(location = 3) in vec3 vWorldPos;
layout(location = 4) in float vVAlpha;
layout(location = 5) in float vVShade;
layout(location = 6) in vec2 vUV1;
layout(location = 7) in vec3 vVColor;
vec2 vUV;
layout(location = 8) in float vVAO;
layout(location = 0) out vec4 outColor;
vec3 cloak_shell(const FxRec F, vec3 col) {
    if (F.cloakM.w < 0.5) return col;
    const vec4 mk = texture(cloakTile, vUV * F.cloakUV.xy + F.cloakUV.zw);
    const int ch = int(F.cloakM.z + 0.5);
    const float m = ch == 1 ? mk.a : ch == 3 ? mk.g : ch == 4 ? mk.b : mk.r;
    return m * F.cloakM.x + F.cloakM.y > F.cloakE.w ? F.cloakE.rgb : col;
}

float cloak_mask(const vec4 uvx, const int ch) {
    const vec4 mk = texture(cloakTile, vUV * uvx.xy + uvx.zw);
    return ch == 1 ? mk.a : ch == 3 ? mk.g : ch == 4 ? mk.b : mk.r;
}

float layer_fresnel(vec4 fr, vec3 nrm);

vec3 cloak_layers(const FxRec F, vec3 behind, vec3 unitCol, float opacity, vec3 nrm) {
    if (F.cloakEnv.w < 0.5) return cloak_shell(F, mix(behind, unitCol, opacity));
    const int code = int(F.cloakEnv.w - 0.5);
    const int ch = code & 15;
    const bool alphaUnderBase = (code & 16) != 0;
    vec3 col = behind;
    if (F.cloakM.w > 0.5 && cloak_mask(F.cloakUV, ch) * F.cloakM.x + F.cloakM.y > F.cloakE.w) col = F.cloakE.rgb * layer_fresnel(F.cloakEF, nrm);
    bool baseDrawn = false;
    if (F.cloakB.w > 0.0 && cloak_mask(F.cloakBUV, ch) * F.cloakB.x + F.cloakB.y > F.cloakB.z) {
        col = mix(col, unitCol, F.cloakB.w);
        baseDrawn = true;
    }
    if (F.cloakA.w > 0.0 && !(alphaUnderBase && baseDrawn)) {
        const float v = cloak_mask(F.cloakAUV, ch) * F.cloakA.x + F.cloakA.y;
        if (v > F.cloakA.z) col = mix(col, unitCol + F.cloakEnv.rgb * layer_fresnel(F.cloakEnvF, nrm), clamp(v, 0.0, 1.0) * F.cloakA.w);
    }
    return col;
}

vec3 fog_veil(vec3 rgb) {
    if (g.fogExtent.z < 0.5) return rgb;
    float a = texture(fogMap, vWorldPos.xy / g.fogExtent.xy).r;
    return rgb * (1.0 - a);
}

float shadow_factor() {
    vec3 ndc = vLightPos.xyz / vLightPos.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z > 1.0) return 1.0;
    float cur = ndc.z;
    float texel = g.shadowParams.x;
    float bias = g.shadowParams.y;
    float lit = 0.0;
    if (g.shadowExtra.x > 0.0) {
        const vec2 kDisc[16] = vec2[16](
            vec2(-0.9420, -0.3991), vec2(0.9456, -0.7689), vec2(-0.0942, -0.9294), vec2(0.3450, 0.2939),
            vec2(-0.9159, 0.4577), vec2(-0.8154, -0.8791), vec2(-0.3828, 0.2768), vec2(0.9748, 0.7565),
            vec2(0.4432, -0.9751), vec2(0.5374, -0.4737), vec2(-0.2650, -0.4189), vec2(0.7920, 0.1909),
            vec2(-0.2419, 0.9971), vec2(-0.8141, 0.9144), vec2(0.1998, 0.7864), vec2(0.1438, -0.1410));
        const float ang = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
        const mat2 rot = mat2(cos(ang), sin(ang), -sin(ang), cos(ang));
        vec2 dzduv = vec2(0.0);
        {
            const vec3 dx = dFdx(vec3(uv, cur)), dy = dFdy(vec3(uv, cur));
            const float det = dx.x * dy.y - dx.y * dy.x;
            if (abs(det) > 1e-12) dzduv = vec2(dy.y * dx.z - dx.y * dy.z, dx.x * dy.z - dy.x * dx.z) / det;
            const float lim = 0.02 / max(texel * g.shadowExtra.x, 1e-6);
            dzduv = clamp(dzduv, vec2(-lim), vec2(lim));
        }
        for (int i = 0; i < 16; ++i) {
            const vec2 off = rot * kDisc[i] * texel * g.shadowExtra.x;
            lit += texture(shadowMap, vec3(uv + off, cur - bias + (g.shadowExtra.y > 0.5 ? dot(dzduv, off) : 0.0)));
        }
        return lit / 16.0;
    }
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            lit += texture(shadowMap, vec3(uv + vec2(dx, dy) * texel, cur - bias));
        }
    return lit / 9.0;
}
float height_fog_f() {
    if (g.heightFog.w < 0.5) return 0.0;
    if (g.heightFog.w > 1.5) {
        const vec3 vv = vWorldPos - g.eyePos.xyz;
        const float dist = length(vv);
        float fi = g.heightFog.x * dist * exp((g.heightFog.z - g.eyePos.z) * g.heightFog.y);
        if (abs(vv.z) > 0.01) {
            const float fT = clamp(g.heightFog.y * vv.z, -80.0, 80.0);
            fi = fT == 0.0 ? 0.0 : fi * (1.0 - exp(-fT)) / fT;
        }
        return clamp(fi, 0.0, 1.0);
    }
    float depth = max(g.heightFog.z + g.heightFog.y - vWorldPos.z, 0.0);
    return clamp(1.0 - exp(-g.heightFog.x * depth), 0.0, 1.0);
}

vec3 height_fog(vec3 rgb) {
    if (g.heightFog.w < 0.5) return rgb;
    return mix(rgb, g.heightFogColor.rgb, height_fog_f());
}

float layer_fresnel(vec4 fr, vec3 nrm) {
    if (fr.w < 0.5) return 1.0;
    float ft = pow(max(1.0 - abs(dot(normalize(nrm), normalize(g.eyePos.xyz - vWorldPos))), 0.0001), fr.x);
    if (fr.w > 1.5) ft = 1.0 - ft;
    return clamp(ft * fr.z + fr.y, 0.0, 1.0);
}

vec3 glow_light(vec4 e4, int emisSel, int uvBits, vec3 n, vec4 te, inout float emisFresnel) {
    const bool gammaModel = g.keySpec.w > 0.5;
    vec3 emis = emisSel == 1 ? vec3(e4.a) : emisSel == 2 ? vec3(e4.r) : emisSel == 3 ? vec3(e4.g) : emisSel == 4 ? vec3(e4.b) : e4.rgb;
    if (gammaModel && g.lightMeta.z > 0.5 && emisSel != 1) emis = to_gamma(emis);
    const float emisK = floor(gAnim.z / 1000.0);
    float emisLess = emisK * 0.01;
    if (te.a > 2.5) {
        float ft = pow(max(1.0 - abs(dot(normalize(n), normalize(g.eyePos.xyz - vWorldPos))), 0.0001), te.x);
        const bool addFirst = te.a > 6.5;
        const float fcode = addFirst ? te.a - 4.0 : te.a;
        const bool fsq = fcode > 4.5;
        const float fmode = fsq ? fcode - 2.0 : fcode;
        if (fmode > 3.5) ft = 1.0 - ft;
        const float fterm = clamp(ft * te.z + te.y, 0.0, 1.0);
        emisFresnel = fsq ? fterm * fterm : fterm;
        if (addFirst) {
            emis = max(emis - emisLess, vec3(0.0));
            emisLess = 0.0;
        }
        emis *= emisFresnel;
    }
    emis = max(emis - emisLess, vec3(0.0));
    if (gammaModel) emis *= g.rigParams.w;
    emis *= (gAnim.z - emisK * 1000.0) * gTint.rgb;
    if ((uvBits & 64) != 0 && g.shadowExtra.z > 0.0) emis = pow(clamp(emis, vec3(0.0), vec3(1.0)), vec3(g.shadowExtra.z));
    if ((uvBits & 64) != 0)
        emis = te.a > 1.5 ? min(emis, vec3(1.0)) * te.rgb
                                      : (pc.team.a > 0.0 && pc.team.a < 1.5 ? min(emis, vec3(1.0)) * pc.team.rgb : vec3(0.0));
    else if (te.a > 0.5 && te.a < 1.5) emis *= te.rgb;
    return emis;
}

vec4 glow_texel(vec4 s, int sel, bool gammaModel) {
    vec4 c = sel == 0 ? vec4(s.rgb, 1.0) : sel == 1 ? vec4(s.a) : sel == 2 ? vec4(s.r) : sel == 3 ? vec4(s.g) : sel == 4 ? vec4(s.b) : s;
    if (gammaModel && g.lightMeta.z > 0.5 && sel != 1) {
        c.rgb = to_gamma(c.rgb);
        if (sel > 1 && sel < 5) c.a = c.r;
    }
    return c;
}

void surface_layer(int op, vec4 c, inout vec3 lit, inout vec3 spec, inout vec3 body) {
    const vec3 rgb = max(c.rgb, vec3(0.0));
    if (op == 3) {
        const float a = clamp(c.a, 0.0, 1.0);
        lit = mix(lit, rgb * gTint.rgb, a);
        spec *= 1.0 - a;
        body *= 1.0 - a;
    } else {
        const vec3 k = op == 1 ? 2.0 * rgb : rgb;
        lit *= k;
        spec *= k;
        body *= k;
    }
}

void main() {
    const int drawRow = rows_from() + 128 + pc.row * 2;
    gAnim = rows[drawRow];
    gTint = rows[drawRow + 1];
    const int fxSlot = int(gTint.w + 0.5);
    const FxRec F = fx[fxSlot & 0xffff];
    gLights = light_list(fxSlot >> 16) & (pc.mat.y > 0.5 ? g.lampKinds.zw : g.lampKinds.xy);
    const int fxKind = kNoFx ? 0 : int(floor(F.head.x + 0.00002));
    vUV = (fxKind == FX_CREEP && F.cloak.x > 0.5 && F.cloak.w > 0.5) ? mat2(F.maskX.xy, F.maskX.zw) * vWorldPos.xy : vUVIn;
    const int uvBits = int((F.head.x - float(fxKind)) * 16384.0 + 0.5);
    const int specChan = (uvBits >> 12) & 3;
    const bool noLocalLights = (uvBits & 16) != 0;
    const bool planarDiffuse = (uvBits & 4) != 0;
    const bool maskUV1 = (uvBits & 2) != 0;
    gDblLambert = (uvBits & 1) != 0;
    if (fxKind == FX_CREEP && F.teamEmissive.a > 0.2 && F.teamEmissive.a < 0.3) gDblLambert = true;
    gGroundBake = fxKind == 0 && F.p0.w > 2.5;
    const bool specAlphaOnly = (uvBits & 8) != 0;
    if (fxKind == FX_GROUNDCLIP && vWorldPos.z < F.p0.x) discard;
    if (fxKind == FX_WATER) {
        const float tsec = F.head.y;
        const vec2 til = F.uv.xy == vec2(0.0) ? vec2(0.125) : F.uv.xy;
        const float ca = cos(F.head.z), sa = sin(F.head.z);
        const vec2 wuv = mat2(ca, sa, -sa, ca) * vWorldPos.xy;
        const vec3 n1 = normal_of(texture(normalMap, wuv * til.x + F.teamEmissive.xy * tsec)).xyz * 2.0 - 1.0;
        const vec3 n2 = normal_of(texture(normalMap, wuv * til.y + F.teamEmissive.zw * tsec)).xyz * 2.0 - 1.0;
        const vec3 wn = normalize(vec3(n1.xy + n2.xy, max(n1.z + n2.z, 0.2)));
        const vec2 suv = gl_FragCoord.xy / max(g.screen.xy, vec2(1.0));
        const vec3 bed = texture(sceneCopy, clamp(suv + wn.xy * F.uv.z, vec2(0.0), vec2(1.0))).rgb;
        const float shW = pc.team.r > 0.5 ? mix(1.0, shadow_factor(), g.shadowParams.z) : 1.0;
        const vec3 lightW = g.rigAmbient.w > 0.5 ? rig_shade(wn, shW, 1.0) : vec3(0.35 + 0.65 * max(wn.z, 0.0) * shW);
        float tintBlend = clamp(F.p0.a, 0.0, 1.0);
        if (g.creepParams.z > 0.0 && F.head.w > 0.0) {
            const float zn = g.creepParams.z, zf = g.creepParams.w;
            const float dBed = zn * zf / (zf - texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r * (zf - zn));
            const float dWat = zn * zf / (zf - gl_FragCoord.z * (zf - zn));
            tintBlend = clamp(F.head.w * max(0.0, dBed - dWat), tintBlend, 1.0);
        }
        vec3 bedC = bed;
        if (F.emisUV.y > 0.0 && g.creepParams.z > 0.0) {
            const float zn = g.creepParams.z, zf = g.creepParams.w;
            const float dBedC = zn * zf / (zf - texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r * (zf - zn));
            const float dWatC = zn * zf / (zf - gl_FragCoord.z * (zf - zn));
            const float depthC = max(0.0, dBedC - dWatC);
            const vec3 eyeDir = normalize(vWorldPos - g.eyePos.xyz);
            const vec3 bottom = vWorldPos + eyeDir * depthC;
            vec2 cuv = F.emisUV.x * bottom.xy;
            cuv.y = 1.0 - cuv.y;
            const vec3 caus = (F.emisUV.z > 0.5 ? texture(alphaMask, cuv).rgb : texture(diffuse, cuv).rgb) * shW;
            bedC += caus * clamp(F.emisUV.y * depthC, 0.0, 1.0);
        }
        vec3 col = g.keySpec.w > 0.5 ? mix(bedC, F.p0.rgb, tintBlend) * lightW
                                     : mix(bedC, F.p0.rgb * lightW, tintBlend);
        const vec3 v = normalize(g.eyePos.xyz - vWorldPos);
        const float fres = clamp(pow(1.0 - max(dot(wn, v), 0.0), max(F.p1.z, 1.0)) + F.p1.w, 0.0, 1.0);
        const vec3 envc = g.rigAmbient.w > 0.5 ? g.rigAmbient.rgb + g.rigColor[0].rgb * 0.5 : vec3(0.5);
        col = mix(col, envc, fres * (1.0 - clamp(length(wn.xy) * F.uv.w * 40.0, 0.0, 0.5)));
        const vec3 l = -normalize(g.lightDir.xyz);
        const vec3 h = normalize(l + v);
        const vec3 keyc = g.rigAmbient.w > 0.5 ? g.rigColor[0].rgb : vec3(1.0);
        col += keyc * pow(max(dot(wn, h), 0.0), max(F.p1.x, 1.0)) * F.p1.y * shW;
        outColor = vec4(fog_veil(height_fog(col)), 1.0);
        return;
    }
    if (!kPlain && pc.team.a >= 1.5) { outColor = vec4(fog_veil(pc.team.rgb), pc.mat.w > 0.0 ? pc.mat.w : 1.0); return; }
    vec3 N = normalize(vNormal);
    const bool cullWinding = !kPlain && pc.mat.x > 350000.0;
    if (cullWinding && !gl_FrontFacing) discard;
    const bool cullOpaque = kPlain ? kOneSided : !cullWinding && pc.mat.x > 250000.0;
    if (cullOpaque) {
        vec3 faceN = cross(dFdx(vWorldPos), dFdy(vWorldPos));
        if (dot(faceN, N) < 0.0) faceN = -faceN;
        if (dot(faceN, g.eyePos.xyz - vWorldPos) < 0.0) discard;
    }
    const bool cullBack = !cullOpaque && pc.mat.x > 150000.0;
    if (!kPlain && cullBack && dot(N, g.eyePos.xyz - vWorldPos) < 0.0) discard;
    const bool twoSided = !cullOpaque && !cullBack && pc.mat.x > 50000.0;
    const float matSpec = cullWinding ? pc.mat.x - 400000.0 : cullOpaque ? pc.mat.x - 300000.0 : cullBack ? pc.mat.x - 200000.0 : twoSided ? pc.mat.x - 100000.0 : pc.mat.x;
    if (twoSided && dot(N, g.eyePos.xyz - vWorldPos) < 0.0) N = -N;
    const bool triDiffuse = planarDiffuse && F.uv.x < 0.0;
    const vec2 nuv = (planarDiffuse && !triDiffuse) ? vWorldPos.xy * (F.uv.xy == vec2(0.0) ? vec2(1.0) : F.uv.xy) + vec2(F.head.z, F.uvClamp.x)
                                                    : vUV;
    float creepEdgeA = 1.0;
    vec3 triW = vec3(0.0);
    vec2 triZ = vec2(0.0), triY = vec2(0.0), triX = vec2(0.0);
    if (triDiffuse) {
        const vec3 gn = normalize(vNormal);
        triW = clamp((abs(gn) - 0.2) * 7.0, 0.0, 1.0);
        triW = triW * triW * triW;
        triW /= max(triW.x + triW.y + triW.z, 1e-5);
        vec3 tp = vWorldPos;
        if (F.head.z > 17.75) tp.z = (inverse(pc.world) * vec4(vWorldPos, 1.0)).z;
        const vec3 src = (tp + vec3(0.0, 0.0, F.uv.y)) * (-F.uv.x);
        const vec2 calc = fract(src.xy) * 0.5;
        vec4 rev = fract(-src.xyzy) * vec4(0.5, 1.0, 1.0, 0.5);
        const float trif = fract(F.head.z);
        if ((trif > 0.2 && trif < 0.3) || trif > 0.7) rev.z = 1.0 - rev.z;
        triZ = vec2(gn.z >= 0.0 ? calc.x : rev.x, rev.y);
        triY = vec2((gn.y >= 0.0 ? rev.x : calc.x) + 0.5, rev.z);
        triX = vec2((gn.x >= 0.0 ? calc.y : rev.w) + 0.5, rev.z);
    }
    vec3 n;
    if (g.rigSpec[1].w > 0.5 && fxKind != FX_CREEP) {
        n = N;
    } else if (triDiffuse && fract(F.head.z) > 0.45) {
        const vec3 ns = (normal_of(textureLod(normalMap, triZ, 0.0)) * triW.z + normal_of(textureLod(normalMap, triY, 0.0)) * triW.y + normal_of(textureLod(normalMap, triX, 0.0)) * triW.x).xyz * 2.0 - 1.0;
        const vec3 tz = cross(vec3(0.0, 1.0, 0.0), N), tv = cross(vec3(0.0, 0.0, 1.0), N);
        vec3 Tt = tz * triW.z + tv * (triW.y + triW.x);
        vec3 Bt = cross(tz, N) * triW.z + cross(tv, N) * (triW.y + triW.x);
        const float tl = dot(Tt, Tt), bl = dot(Bt, Bt);
        n = (tl > 1e-10 && bl > 1e-10) ? normalize(Tt * inversesqrt(tl) * ns.x + Bt * inversesqrt(bl) * ns.y + N * ns.z) : N;
    } else {
        const vec4 ntS = normal_of(texture(normalMap, nuv));
        creepEdgeA = ntS.a;
        vec3 nt = ntS.xyz * 2.0 - 1.0;
        vec3 dp1 = dFdx(vWorldPos), dp2 = dFdy(vWorldPos);
        vec2 du1 = dFdx(nuv), du2 = dFdy(nuv);
        vec3 dp2perp = cross(dp2, N) * basis_turn(dp1, dp2, N), dp1perp = cross(N, dp1) * basis_turn(dp1, dp2, N);
        vec3 T = dp2perp * du1.x + dp1perp * du2.x;
        vec3 B = dp2perp * du1.y + dp1perp * du2.y;
        float tb = max(dot(T, T), dot(B, B));
        n = tb > 1e-12
                ? normalize(mat3(T * inversesqrt(tb), B * inversesqrt(tb), N) * nt)
                : N;
        if (fxKind == FX_CREEP && F.teamEmissive.y > 0.0) {
            const vec2 he = 1.0 / vec2(textureSize(alphaMask2, 0));
            const float ct = F.head.y * F.teamEmissive.x;
            const vec2 cs = vec2(fract(ct), fract(ct * 0.05));
            float ch[3];
            for (int k = 0; k < 3; ++k) {
                const vec2 hu = vUV + (k == 1 ? vec2(he.x, 0.0) : k == 2 ? vec2(0.0, he.y) : vec2(0.0));
                const vec4 hs = texture(alphaMask2, hu);
                ch[k] = clamp(hs.r + (texture(alphaMask, hu + cs).r + texture(alphaMask, hu - cs).r - 1.0) * 2.0 * F.teamEmissive.z * hs.a, 0.0, 1.0);
            }
            const float d0 = clamp((ch[1] - ch[0]) * F.teamEmissive.y, -1.0, 1.0), d1 = clamp((ch[2] - ch[0]) * F.teamEmissive.y, -1.0, 1.0);
            const vec3 ni = normalize(cross(vec3(sqrt(1.0 - d0 * d0), 0.0, d0), vec3(0.0, sqrt(1.0 - d1 * d1), d1)));
            const vec2 hu1 = dFdx(vUV), hu2 = dFdy(vUV);
            const vec3 Th = dp2perp * hu1.x + dp1perp * hu2.x, Bh = dp2perp * hu1.y + dp1perp * hu2.y;
            const float thb = max(dot(Th, Th), dot(Bh, Bh));
            const float ccov = texture(creepMap, (vWorldPos.xy - F.p0.xy) / max(F.p0.zw, vec2(1e-3))).r;
            if (thb > 1e-12) n = normalize(mix(n, normalize(mat3(Th * inversesqrt(thb), Bh * inversesqrt(thb), N) * ni), clamp((ccov - 0.74) * 4.0, 0.0, 1.0)));
        }
    }
    vec3 l = -normalize(g.lightDir.xyz);
    float dl = abs(dot(n, l));
    const bool unshaded = matSpec < -0.5;
    const bool takesLight = !unshaded || fxKind == FX_CREEP;
    const bool noShadow = (int(F.emis2T.w + 0.5) & 131072) != 0;
    float shF = takesLight && !noShadow ? mix(1.0, shadow_factor(), g.shadowParams.z) : 1.0;
    float shade = 0.35 + 0.65 * dl * shF;
    const float aoSel = fract(pc.mat.z);
    const vec2 aoUV = aoSel > 0.7 ? vec2(vUV.x, 1.0 - vUV.y) : aoSel > 0.4 ? vec2(vUV1.x, 1.0 - vUV1.y) : aoSel > 0.2 ? vUV1 : vUV;
    const bool shadeAO = g.shadowExtra.w < 0.5 && g.keySpec.w > 0.5 && g.rigAmbient.w > 0.5;
#ifdef NO_AO_LAYER
    const float aoRead = 1.0;
#else
    const float aoRead = texture(aoMap, aoUV).g;
#endif
    const float aoLayer = aoRead * clamp(vVAO, 0.0, 1.0) * (shadeAO ? vVShade : 1.0);
    float aoUsed = aoLayer;
    vec3 shadeRGB = takesLight && g.rigAmbient.w > 0.5 ? rig_shade(n, shF, aoLayer) : vec3(shade);
    vec2 duv = vUV;
    if (F.head.z != 0.0 || (F.uv.xy != vec2(0.0) && F.uv.xy != vec2(1.0))) {
        const vec2 til = F.uv.xy == vec2(0.0) ? vec2(1.0) : F.uv.xy;
        duv = layer_uv(vUV, til, F.head.z, vec2(0.0));
    }
    if (planarDiffuse && !triDiffuse) duv = vWorldPos.xy * (F.uv.xy == vec2(0.0) ? vec2(1.0) : F.uv.xy) + vec2(F.head.z, F.uvClamp.x);
    vec4 t;
    if (triDiffuse) {
        t = textureLod(diffuse, triZ, 0.0) * triW.z + textureLod(diffuse, triY, 0.0) * triW.y + textureLod(diffuse, triX, 0.0) * triW.x;
    } else {
        vec2 suv = duv + gAnim.xy;
        const int dClamp = int(F.uvClamp.x + 0.5);
        if (dClamp != 0 && !planarDiffuse) {
            const vec2 h = 0.5 / vec2(textureSize(diffuse, 0));
            if ((dClamp & 1) != 0) suv.x = clamp(suv.x, h.x, 1.0 - h.x);
            if ((dClamp & 2) != 0) suv.y = clamp(suv.y, h.y, 1.0 - h.y);
        }
        t = texture(diffuse, suv);
    }
    t.rgb *= layer_fresnel(F.fresD, n);
    const bool gammaModel = g.keySpec.w > 0.5;
    if (gammaModel) t.rgb = to_gamma(t.rgb);
    if (!kPlain && pc.mat.y > 3.5 && pc.mat.y < 5.5) {
        const float weight = clamp(t.a * (pc.mat.w > 0.0 ? pc.mat.w : 1.0) * min(vVAlpha, 1.0), 0.0, 1.0);
        const float neutral = pc.mat.y > 4.5 ? 0.5 : 1.0;
        outColor = vec4(mix(vec3(neutral), t.rgb * vVColor, weight), 1.0);
        return;
    }
    float dissolveEdge = 0.0;
    if (fxKind == FX_DISSOLVE) {
        const float h = fx_hash(floor(vUV * 96.0));
        if (h > F.p0.x) discard;
        dissolveEdge = smoothstep(F.p0.x - 0.08, F.p0.x, h);
    }
    const bool constAlpha = pc.mat.y > 0.5 && floor(pc.mat.z) > 4.5 && floor(pc.mat.z) < 5.5 && g.screen.x > -1.0;
    const bool maskCover = abs(pc.mat.y - 1.25) < 0.1 && g.screen.x > -1.0;
    float cutA = t.a;
    const bool maskTest = pc.mat.y > 0.0 && pc.mat.y <= 0.5 && floor(pc.mat.z) > 7.5;
    if (!kPlain && pc.mat.y > 0.0 && pc.mat.y <= 0.5 && pc.mat.z >= 1.0) {
        vec2 cuv = vUV;
        if (maskTest) {
            if (maskUV1) cuv = vUV1;
            if (F.maskX.w > 1.5 && F.maskX.w < 2.5) cuv = gl_FragCoord.xy / max(g.screen.xy, vec2(1.0));
            if (F.maskX.w > 0.5) cuv = layer_uv(cuv, F.maskX.xy, F.maskX.z, F.maskO.xy);
            if (F.maskX.w > 2.5) cuv = clamp(cuv, vec2(0.0), vec2(1.0));
            if (F.maskO.z > 0.5) cuv.x = clamp(cuv.x, 0.0, 1.0);
            if (F.maskO.w > 0.5) cuv.y = clamp(cuv.y, 0.0, 1.0);
        }
        const vec4 cm = texture(alphaMask, cuv);
        const int cc = int(floor(pc.mat.z)) & 7;
        cutA = cc == 1 ? cm.a : cc == 2 ? cm.r : cc == 3 ? cm.g : cm.b;
        if (maskTest) cutA = clamp(cutA * (1.0 + F.uv.z) + F.uv.w, 0.0, 1.0);
    }
    if (!kPlain && !constAlpha && !maskCover && (pc.team.a <= -1.5 || maskTest || (pc.mat.w < -1.5 && pc.mat.y > 0.0 && pc.mat.y <= 0.5)) && pc.mat.y > -0.5 && cutA < ((pc.mat.y > 0.0 && pc.mat.y <= 0.5) ? pc.mat.y * 2.0 : 0.5)) discard;
    const bool blended = !kPlain && (pc.mat.y > 1.5 || (pc.mat.y > 0.5 && pc.mat.z > 0.5));
    const float teamMix = g.fogExtent.w > 0.0 ? clamp(pow(max(t.a, 0.0), g.fogExtent.w), 0.0, 1.0) : t.a;
    const bool blendedTeam = blended && abs(pc.team.a - 1.25) < 0.1;
    vec3 base = (blendedTeam || (!blended && pc.team.a >= 0.0 && pc.mat.w > -0.5)) ? mix(pc.team.rgb, t.rgb, teamMix) : t.rgb;
    {
        const int decalRule = int(F.emis2T.w + 0.5) >> 18;
        vec4 dc = texture(decalTex, (decalRule & 1) != 0 ? vUV : vUV1);
        if (gammaModel) dc.rgb = to_gamma(dc.rgb);
        const int decalOp = (decalRule >> 1) & 7;
        if (decalOp == 0) base = mix(base, dc.rgb, dc.a);
        else if (decalOp < 3) base *= dc.rgb * float(decalOp);
        else base += dc.rgb * (decalOp == 3 ? dc.a : 1.0);
    }
    base *= gTint.rgb;
    if (!shadeAO) base *= vVShade;
    if (fxKind == FX_FLASH) base = mix(base, F.p0.rgb, clamp(F.p0.w, 0.0, 1.0));
    const float difK = floor(gAnim.w / 1000.0);
    const float difM = gAnim.w - difK * 1000.0;
    vec3 difBase = difK > 0.5 ? clamp(base * difM + vec3(difK * 0.01), 0.0, 1.0) : base * difM;
    vec3 lit = unshaded ? difBase : difBase * (shadeRGB + (noLocalLights ? vec3(0.0) : point_lights(vWorldPos, n, aoLayer)));
    if (fxKind == FX_HIGHLIGHT) lit *= F.p0.x;
    const int emisSel = (uvBits >> 7) & 7;
    vec2 euv = (uvBits & 32) != 0 ? vUV1 : vUV;
    if (F.mask2Lv.z > 0.0) {
        const float ep = floor(F.mask2Lv.z / 16.0);
        const vec2 es = vec2(F.mask2Lv.z - 16.0 * ep, F.mask2Lv.w);
        euv = (ep > 2.5 ? vWorldPos.xy : ep > 1.5 ? vWorldPos.xz : ep > 0.5 ? vWorldPos.yz : euv) * es;
    }
    if (F.emisUV.w != 0.0) {
        euv = layer_turn(F.emisUV.w) * (euv - vec2(0.5)) + vec2(0.5);
    }
    euv += F.emisUV.xy;
    if ((uvBits & 1024) != 0) euv = clamp(euv, vec2(0.0), vec2(1.0));
    {
        const int eClamp = int(F.uvClamp.y + 0.5);
        if (eClamp != 0 && F.mask2Lv.z > -0.5 && F.mask2Lv.z < 16.0) {
            const vec2 h = 0.5 / vec2(textureSize(emissive, 0));
            if ((eClamp & 1) != 0) euv.x = clamp(euv.x, h.x, 1.0 - h.x);
            if ((eClamp & 2) != 0) euv.y = clamp(euv.y, h.y, 1.0 - h.y);
        }
    }
    if (F.mask2Lv.z < -0.5) {
        const float code = -F.mask2Lv.z;
        const float rows = floor(code / 64.0), cols = code - 64.0 * rows;
        const float fr = mod(floor(F.mask2Lv.w + 0.001), rows * cols);
        const vec2 cell = vec2(mod(fr, cols), floor(fr / cols));
        euv = (((uvBits & 1024) != 0 ? clamp(euv, vec2(0.0), vec2(0.9999)) : fract(euv)) + cell) / vec2(cols, rows);
    }
    const vec4 e4 = texture(emissive, euv);
    float emisFresnel = 1.0;
    vec3 emis = glow_light(e4, emisSel, uvBits, n, F.teamEmissive, emisFresnel);

    vec4 specS = texture(specular, vUV);
    if (triDiffuse && fract(F.head.z) > 0.45)
        specS = textureLod(specular, triZ, 0.0) * triW.z + textureLod(specular, triY, 0.0) * triW.y + textureLod(specular, triX, 0.0) * triW.x;
    vec3 specColor = specAlphaOnly ? vec3(specS.a) : specChan == 1 ? vec3(specS.r) : specChan == 2 ? vec3(specS.g) : specChan == 3 ? vec3(specS.b) : specS.rgb;
    specColor *= layer_fresnel(F.fresS, n);
    vec3 spec = vec3(0.0);
    if (dot(specColor, specColor) > 0.0 && !unshaded) {
        vec3 v = normalize(g.eyePos.xyz - vWorldPos);
        vec3 h = normalize(l + v);
        float gloss = matSpec > 0.0 ? matSpec : max(g.shadowParams.w, 1.0);
        float sp = pow(max(dot(n, h), 0.0), gloss);
        spec = specColor * sp * dl * shF * g.eyePos.w;
        if (gammaModel) {
            const float pw = clamp(gloss, 1.0, 512.0);
            const float dim = g.keySpec.w > 1.5 ? 1.0 : clamp(-0.000004444 * pw * pw + 0.004333 * pw + 0.0020834, 0.0, 1.0);
            const vec3 specIn = F.p0.w > 2.5 ? vec3(dot(specColor, vec3(0.3, 0.59, 0.11))) : F.p0.w > 1.5 ? to_gamma(specColor) : specColor;
            const float specASel = specAlphaOnly ? specS.a : 1.0;
            const bool specLevels = (fxKind == 0 || (fxKind == FX_CLOAK && F.cloak.w > 0.5)) && F.p0.w > 0.5;
            const float specA = ((int(fract(g.lightDir.w) * 8.0 + 0.5) & 1) == 0 || F.p0.w > 2.5) ? 1.0 : specLevels ? clamp(specASel * F.p0.x + F.p0.y, 0.0, 1.0) : specASel;
            const vec3 specL = (specLevels ? clamp(specIn * F.p0.x + F.p0.y, 0.0, 1.0) * F.p0.z : specColor * (1.0 + F.head.w)) * specA;
            const float specCut = ((floor(g.lightDir.w) > 1.5 || gDblLambert) && (int(fract(g.lightDir.w) * 8.0 + 0.5) & 2) == 0) ? 0.5 : 0.0;
            spec = specL * dim * g.keySpec.rgb * sp * step(specCut, dot(n, -g.rigDir[0].xyz)) * shF * g.rigDir[0].w * g.eyePos.w;
            if (g.rigSpec[0].w > 0.5)
                for (int li = 1; li < 3; ++li) {
                    const vec3 ld = -g.rigDir[li].xyz;
                    const float spl = pow(max(dot(n, normalize(ld + v)), 0.0), gloss);
                    spec += specColor * dim * (1.0 + F.head.w) * g.rigSpec[li].rgb * spl * step(0.0, dot(n, ld)) * g.rigDir[li].w * g.eyePos.w;
                }
            if (g.lightMeta.w != 0.0) spec += specL * dim * point_spec(vWorldPos, n, v, gloss) * g.eyePos.w;
        }
    }
    if (F.emis2T.w > 0.5) {
        const int rules = int(F.emis2T.w + 0.5);
        if ((rules & 512) != 0 && !unshaded && g.rigAmbient.w > 0.5) {
            const float aoOwn = g.rigSpec[2].w > 0.5 ? 1.0 : texture(alphaMask2, aoUV).a;
            aoUsed = aoLayer * aoOwn;
            const vec3 shaded = rig_shade(n, shF, aoUsed);
            lit += difBase * gLampShaded * (aoOwn - 1.0) * (fxKind == FX_HIGHLIGHT ? F.p0.x : 1.0);
            gLampAll += gLampShaded * (aoOwn - 1.0);
            gLampShaded *= aoOwn;
            lit += difBase * (shaded - shadeRGB) * (fxKind == FX_HIGHLIGHT ? F.p0.x : 1.0);
            shadeRGB = shaded;
        }
        vec4 e1 = e4;
        if ((rules & 2048) != 0) {
            const int plane = (rules >> 12) & 7;
            const vec3 at = plane > 3 ? (inverse(pc.world) * vec4(vWorldPos, 1.0)).xyz : vWorldPos;
            const vec2 pair = (plane & 3) == 1 ? at.yz : (plane & 3) == 2 ? at.xz : at.xy;
            vec2 puv = layer_turn(F.emisUV.w) * (pair * vec2(F.mask2Lv.w, F.uvClamp.w) - vec2(0.5)) + vec2(0.5) + F.emisUV.xy;
            if ((uvBits & 1024) != 0) puv = clamp(puv, vec2(0.0), vec2(1.0));
            e1 = texture(emissive, puv);
            emis = glow_light(e1, emisSel, uvBits, n, F.teamEmissive, emisFresnel);
        }
        if ((rules & 1024) != 0) emis *= max(glow_texel(e1, (rules & 64) != 0 ? 5 : emisSel, gammaModel).a - floor(gAnim.z / 1000.0) * 0.01, 0.0);
        if ((rules & 2) != 0) {
            vec4 c1 = glow_texel(e1, (rules & 64) != 0 ? 5 : emisSel, gammaModel);
            if ((rules & 128) != 0) c1 = vec4(1.0) - c1;
            c1 = c1 * (gAnim.z - floor(gAnim.z / 1000.0) * 1000.0) + F.emisUV.z;
            if ((rules & 256) != 0) c1 = clamp(c1, 0.0, 1.0);
            surface_layer((rules >> 4) & 3, c1 * emisFresnel, lit, spec, difBase);
            emis = vec3(0.0);
        }
        if ((rules & 13) != 0) {
            const float code = F.emis2.w;
            const float uvs = floor(code / 256.0);
            const float sel2 = floor((code - 256.0 * uvs) / 16.0);
            const int op2 = int(code - 256.0 * uvs - 16.0 * sel2 + 0.5);
            vec2 e2uv = uvs > 0.5 ? vUV1 : vUV;
            bool e2out = false;
            if (F.uvClamp.z > 0.0) {
                const float e2c = cos(F.uvClamp.w), e2s = sin(F.uvClamp.w);
                e2uv = mat2(e2c, e2s, -e2s, e2c) * ((e2uv - vec2(0.5)) * F.uvClamp.z) + vec2(0.5);
                e2out = any(lessThan(e2uv, vec2(0.0))) || any(greaterThan(e2uv, vec2(1.0)));
            }
            const vec4 s2 = e2out ? vec4(0.0) : texture(emissive2, e2uv);
            const int cs = int(sel2 + 0.5);
            vec4 c2 = cs == 1 ? vec4(s2.a) : cs == 2 ? vec4(s2.r) : cs == 3 ? vec4(s2.g) : cs == 4 ? vec4(s2.b) : cs == 5 ? s2 : vec4(s2.rgb, 1.0);
            const bool fres2Alpha = F.fresE2.w > 9.5;
            const float f2 = layer_fresnel(fres2Alpha ? vec4(F.fresE2.xyz, F.fresE2.w - 10.0) : F.fresE2, n);
            if ((rules & 12) != 0) {
                if ((rules & 32768) != 0) c2 = vec4(1.0) - c2;
                c2 = c2 * F.emis2.x + F.emis2.y;
                if ((rules & 65536) != 0) c2 = clamp(c2, 0.0, 1.0);
                c2 *= f2;
                if ((rules & 4) != 0) surface_layer(op2, c2, lit, spec, difBase);
                else if (op2 == 3) emis = mix(emis, max(c2.rgb, vec3(0.0)) * F.emis2.z * gTint.rgb * (gammaModel ? g.rigParams.w : 1.0), clamp(c2.a, 0.0, 1.0));
                else emis *= (op2 == 1 ? 2.0 : 1.0) * max(c2.rgb, vec3(0.0));
            } else {
                c2 = c2 * F.emis2.x + F.emis2.y;
                vec3 k2 = vec3(F.emis2.z) * gTint.rgb * f2;
                if (gammaModel) k2 *= g.rigParams.w;
                if (op2 == 2) emis += max(c2.rgb * c2.a, vec3(0.0)) * k2 * (fres2Alpha ? f2 : 1.0);
                else if (op2 == 6) emis += max(c2.rgb, vec3(0.0)) * k2;
                else if (op2 == 4) emis += clamp(c2.a, 0.0, 1.0) * F.emis2T.rgb * k2;
                else if (op2 == 3) emis = mix(emis, max(c2.rgb, vec3(0.0)) * k2, clamp(c2.a, 0.0, 1.0));
                else if (op2 == 0) emis *= max(c2.rgb, vec3(0.0));
                else if (op2 == 1) emis *= 2.0 * max(c2.rgb, vec3(0.0));
            }
        }
    }
    emis += F.p0.yzw * dissolveEdge * 4.0 * float(fxKind == FX_DISSOLVE);
    float cover = 1.0;
    if (fxKind == FX_CREEP) {
        const float cov = texture(creepMap, (vWorldPos.xy - F.p0.xy) / max(F.p0.zw, vec2(1e-3))).r;
        const float nz = texture(alphaMask, vWorldPos.xy * 0.25).r - 0.5;
        cover = smoothstep(0.35, 0.65, cov + nz * F.p1.x);
        float specEdge = 1.0;
        if (F.p1.y > 0.0) {
            const float ca = cov * creepEdgeA;
            cover = ca >= F.p1.z ? 1.0 : clamp((ca - F.p1.w) / max(F.p1.z - F.p1.w, 1e-3), 0.0, 1.0);
            const float inner = F.p1.y > 1.5 ? clamp((cov - 0.74) * 4.0, 0.0, 1.0) : 0.0;
            if (ca < F.p1.z) lit *= mix(vec3(1.1, 1.0, 1.1), vec3(1.0), inner);
            cover = mix(cover, 1.0, inner);
            specEdge = clamp(creepEdgeA * 5.0 - 0.5, 0.0, 1.0);
        }
        if (F.cloak.x > 0.5) {
            cover *= 1.0 - clamp((vWorldPos.z - F.cloak.y) / max(F.cloak.z, 1e-3), 0.0, 1.0);
        }
        if (cover <= 0.003) discard;
        if (g.creepParams.x > 0.0) {
            const vec3 cv = normalize(g.eyePos.xyz - vWorldPos);
            const vec3 ch = normalize(l + cv);
            spec = max(specColor, vec3(0.04)) * pow(max(dot(n, ch), 0.0), max(g.creepParams.y, 1.0)) * g.creepParams.x * shF * specEdge;
        }
    } else
    {
        float mcov = 1.0;
        if (pc.mat.y > 0.5 && pc.mat.z > 0.5) {
            vec2 muv = maskUV1 ? vUV1 : vUV;
            if (F.maskX.w > 1.5 && F.maskX.w < 2.5) muv = gl_FragCoord.xy / max(g.screen.xy, vec2(1.0));
            if (F.maskX.w > 0.5) muv = layer_uv(muv, F.maskX.xy, F.maskX.z, F.maskO.xy);
            if (F.maskX.w > 2.5) muv = clamp(muv, vec2(0.0), vec2(1.0));
            if (F.maskO.z > 0.5) muv.x = clamp(muv.x, 0.0, 1.0);
            if (F.maskO.w > 0.5) muv.y = clamp(muv.y, 0.0, 1.0);
            const vec4 am = texture(alphaMask, muv);
            const int ch = int(pc.mat.z + 0.5);
            mcov = (ch == 1 || ch == 7) ? am.a : ch == 2 ? am.r : ch == 3 ? am.g : ch == 4 ? am.b : ch == 6 ? t.a : 1.0;
            mcov = clamp(mcov * (1.0 + F.uv.z) + F.uv.w, 0.0, 1.0) * layer_fresnel(F.fresM, n);
            if (ch == 7) mcov *= t.a;
        }
        if (pc.mat.y > 0.5 && F.mask2X.w > 0.5) {
            const vec4 a2 = texture(alphaMask2, layer_uv(vUV, F.mask2X.xy, F.mask2X.z, F.mask2O.xy));
            const int ch2 = int(F.mask2X.w + 0.5);
            const float m2 = ch2 == 1 ? a2.a : ch2 == 2 ? a2.r : ch2 == 3 ? a2.g : a2.b;
            mcov *= clamp(m2 * F.mask2Lv.x + F.mask2Lv.y, 0.0, 1.0) * layer_fresnel(F.fresM2, n);
        }
        if (abs(pc.mat.y - 3.0) < 0.5) {
            cover = (fract(pc.mat.y) > 0.2 ? 1.0 : t.a) * mcov;
        } else if (abs(pc.mat.y - 1.0) < 0.5 && pc.mat.z > 0.5) {
            cover = mcov;
        } else if (abs(pc.mat.y - 2.0) < 0.5) {
            lit *= mcov; spec *= mcov; emis *= mcov;
            if (fract(pc.mat.y) > 0.2) lit *= t.a;
        }
    }
    if (pc.mat.w > 0.0) cover *= pc.mat.w;
    if (vVAlpha <= 1.0) cover *= vVAlpha;
    if (pc.mat.y > 99.0) {
        const vec2 suv = gl_FragCoord.xy / max(g.screen.xy, vec2(1.0));
        const int dbits = int(pc.mat.w + 0.5);
        const bool nmap = (dbits & 1) != 0, dfix = (dbits & 2) != 0, vflip = (dbits & 4) != 0;
        const vec2 duv = nmap ? vUV1 : vUV;
        vec3 nd = n;
        if (nmap) {
            const vec3 nt = normal_of(texture(normalMap, duv)).xyz * 2.0 - 1.0;
            const vec3 dp1 = dFdx(vWorldPos), dp2 = dFdy(vWorldPos);
            const vec2 du1 = dFdx(duv), du2 = dFdy(duv);
            const vec3 dp2perp = cross(dp2, N) * basis_turn(dp1, dp2, N), dp1perp = cross(N, dp1) * basis_turn(dp1, dp2, N);
            const vec3 T = dp2perp * du1.x + dp1perp * du2.x, B = dp2perp * du1.y + dp1perp * du2.y;
            const float tb = max(dot(T, T), dot(B, B));
            nd = tb > 1e-12 ? normalize(mat3(T * inversesqrt(tb), B * inversesqrt(tb), N) * nt) : N;
        }
        const vec4 sm = texture(alphaMask, duv);
        const int schan = (dbits >> 4) & 3;
        const float k = (pc.mat.y - 100.0) * pc.mat.z * ((dbits & 64) != 0 ? 1.0 : layer_fresnel(F.fresM, N)) * (schan == 1 ? sm.r : schan == 2 ? sm.g : schan == 3 ? sm.b : sm.a);
        const vec4 c0 = g.viewProj * vec4(vWorldPos, 1.0);
        const vec4 c1 = g.viewProj * vec4(vWorldPos + nd * k, 1.0);
        const vec2 shift = (dbits & 8) != 0 ? c1.xy / c1.w - c0.xy / c0.w : (g.viewProj * vec4(nd * k, 0.0)).xy / c0.w;
        const vec2 off = shift * (vflip ? vec2(0.5, -0.5) : vec2(0.5));
        vec2 ruv = clamp(suv + off, vec2(0.0), vec2(1.0));
        if (dfix && g.creepParams.z > 0.0) {
            const float zn = g.creepParams.z, zf = g.creepParams.w;
            const ivec2 dpx = clamp(ivec2(ruv * g.screen.xy), ivec2(0), ivec2(g.screen.xy) - 1);
            const float dS = zn * zf / (zf - texelFetch(sceneDepth, dpx, 0).r * (zf - zn));
            const float dP = zn * zf / (zf - gl_FragCoord.z * (zf - zn));
            if (dS < dP) ruv = suv;
        }
        outColor = vec4(texture(sceneCopy, ruv).rgb, 1.0);
        return;
    }
    if (fxKind == FX_CLOAK && F.cloak.w < 0.5) {
        const vec2 suv = gl_FragCoord.xy / max(g.screen.xy, vec2(1.0));
        const vec2 wob = vec2(sin(F.head.y * 2.1 + vWorldPos.y * 3.0), cos(F.head.y * 1.7 + vWorldPos.x * 3.0));
        const vec2 off = (n.xy + 0.35 * wob) * F.p0.y;
        const vec3 behind = texture(sceneCopy, clamp(suv + off, vec2(0.0), vec2(1.0))).rgb;
        const vec3 v = normalize(g.eyePos.xyz - vWorldPos);
        const float rim = pow(1.0 - clamp(abs(dot(n, v)), 0.0, 1.0), 3.0);
        outColor = vec4(cloak_layers(F, behind, fog_veil(lit + spec + emis), clamp(F.p0.x + rim * 0.25, 0.0, 1.0), n), 1.0);
        return;
    }
    vec3 env = vec3(0.0);
    if (F.p1.x > 0.0 && fxKind != FX_CREEP) {
        const int ecode = int(F.p1.y + 0.5);
        const bool mClamp = (ecode & 128) != 0, mInvert = (ecode & 64) != 0;
        const int emode = (ecode & 63) / 16;
        const vec3 er = (emode == 0 || emode == 1) ? reflect(normalize(vWorldPos - g.eyePos.xyz), n) : n;
        vec2 euv = vec2(atan(er.y, er.x) * 0.15915494 + 0.5, acos(clamp(er.z, -1.0, 1.0)) * 0.31830989);
        if (emode == 1 || emode == 2) euv = vec2(er.x, er.z) * vec2(0.5, -0.5) + 0.5;
        const vec4 ec4 = (emode == 1 || emode == 2) ? texture(envMap, euv) : textureLod(envMap, euv, 1.0);
        vec3 ec = ec4.rgb;
        if (gammaModel) ec = to_gamma(ec);
        ec *= layer_fresnel(F.fresE, n);
        const vec4 mk = texture(envMask, (ecode & 256) != 0 ? vUV1 : vUV);
        const int mc = (ecode & 63) - emode * 16;
        vec3 mask = mc == 0 ? vec3(1.0) : mc == 1 ? vec3(mk.a) : mc == 2 ? vec3(mk.r) : mc == 3 ? vec3(mk.g)
                  : mc == 4 ? vec3(mk.b) : mc == 5 ? mk.rgb : mk.rgb * mk.a;
        if (mInvert && mc != 0) mask = vec3(1.0) - mask;
        float ownAlpha = ec4.a;
        if ((ecode & 512) != 0) {
            ownAlpha *= F.p1.x * float(ecode >> 11) / 64.0;
            if ((ecode & 1024) != 0) ownAlpha = clamp(ownAlpha, 0.0, 1.0);
        }
        mask *= ownAlpha * layer_fresnel(F.fresEM, n);
        vec3 mlev = max(mask * F.p1.z + F.p1.w, vec3(0.0));
        if (mClamp) mlev = min(mlev, vec3(1.0));
        env = ec * F.p1.x * mlev;
    }
    if (int(pc.mat.z + 0.5) == 7 && abs(pc.mat.y - 1.0) < 0.5) env /= max(cover, 0.02);
    if (g.screen.z > 9.5) {
        const int part = int(g.screen.z - 9.5);
        const vec3 keyPart = max(rig_shade(n, shF, aoUsed) - rig_shade(n, 0.0, aoUsed), vec3(0.0));
        const vec3 roomPart = rig_shade(n, 0.0, 1.0) - g.rigAmbient.rgb * g.rigParams.y;
        const vec3 soft = max(shadeRGB - keyPart, vec3(0.0));
        const vec3 whole = max(roomPart + g.rigAmbient.rgb * g.rigParams.y, vec3(1e-5));
        const vec3 flatPart = soft * clamp(g.rigAmbient.rgb * g.rigParams.y / whole, 0.0, 1.0);
        const vec3 only = part == 1 ? difBase * flatPart : part == 2 ? difBase * keyPart : part == 3 ? difBase * (soft - flatPart)
                        : part == 4 ? difBase * gLampAll : part == 5 ? spec : part == 6 ? emis : env;
        outColor = vec4(only * vVColor, cover);
        return;
    }
    vec3 outRGB = (lit + spec + emis + env) * vVColor * ((abs(pc.mat.y - 2.0) < 0.5 && pc.mat.w > 0.0) ? pc.mat.w : 1.0);
    if (F.uvClamp.z > 0.0 && F.cloakEF.x > 0.0) {
        const float zm = max(outRGB.r, max(outRGB.g, outRGB.b));
        const vec3 zh = zm > 1e-5 ? outRGB / zm : vec3(1.0);
        outRGB = F.cloakEnvF.x * pow(max(zm, 0.0), F.cloakEF.x) * mix(zh, vec3(1.0), F.cloakEnvF.y);
    }
    const bool additiveOut = abs(pc.mat.y - 2.0) < 0.5 || abs(pc.mat.y - 3.0) < 0.5;
    const vec3 fogged = (additiveOut && g.heightFogColor.w > 0.5) ? outRGB * (1.0 - height_fog_f()) : height_fog(outRGB);
    if (fxKind == FX_CLOAK) {
        const vec2 suv = gl_FragCoord.xy / max(g.screen.xy, vec2(1.0));
        const vec2 wob = vec2(sin(F.head.y * 2.1 + vWorldPos.y * 3.0), cos(F.head.y * 1.7 + vWorldPos.x * 3.0));
        const vec2 off = (n.xy + 0.35 * wob) * F.cloak.y;
        const vec3 behind = texture(sceneCopy, clamp(suv + off, vec2(0.0), vec2(1.0))).rgb;
        const vec3 v = normalize(g.eyePos.xyz - vWorldPos);
        const float rim = pow(1.0 - clamp(abs(dot(n, v)), 0.0, 1.0), 3.0);
        outColor = vec4(cloak_layers(F, behind, fog_veil((uvBits & 2048) != 0 ? outRGB : fogged), clamp(F.cloak.x + rim * 0.25, 0.0, 1.0) * cover, n), 1.0);
        return;
    }
    outColor = vec4(fog_veil((uvBits & 2048) != 0 ? outRGB : fogged), cover);
    if (!kPlain && F.mask2O.z > 0.0 && pc.mat.y > 0.5 && pc.mat.y < 3.5 && g.creepParams.z > 0.0) {
        const float zn = g.creepParams.z, zf = g.creepParams.w;
        const float behind = zn * zf / (zf - texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r * (zf - zn));
        const float here = zn * zf / (zf - gl_FragCoord.z * (zf - zn));
        const float fade = clamp((behind - here) / F.mask2O.z, 0.0, 1.0);
        if (abs(pc.mat.y - 2.0) < 0.5) outColor.rgb *= fade;
        else outColor.a *= fade;
    }
    if (g.screen.z > 4.5 && g.screen.z < 5.5 && pc.mat.y > 0.5) {
        outColor = vec4(cover > 0.8 ? vec3(1, 0, 0) : cover > 0.6 ? vec3(0, 1, 0) : cover > 0.4 ? vec3(0, 0, 1) : vec3(0.0), 1.0);
        return;
    }
    if (g.screen.z > 6.5) {
        const vec3 vv = normalize(g.eyePos.xyz - vWorldPos);
        outColor = vec4(vec3(abs(dot(g.screen.z > 7.5 ? normalize(vNormal) : n, vv))) * 0.5, 1.0);
        return;
    }
    if (abs(floor(pc.mat.y + 0.01) - 2.0) < 0.5) outColor.a = clamp(max(outColor.r, max(outColor.g, outColor.b)), 0.0, 1.0);
    if (g.screen.w > 0.5 && pc.mat.y < 0.6 && !unshaded && g.rigAmbient.w > 0.5) {
        const vec3 occl = difBase * (max(shadeRGB - rig_shade(n, shF, 0.0), vec3(0.0)) + gLampShaded);
        const vec3 tot = lit + spec + emis + env;
        outColor.a = 1.0 - clamp(max(occl.r, max(occl.g, occl.b)) / max(max(tot.r, max(tot.g, tot.b)), 1e-4), 0.0, 1.0);
    }
    if (g.screen.z > 0.5 && pc.mat.y < 0.5) {
        const float le = max(emis.r, max(emis.g, emis.b));
        const vec3 tot = lit + spec + emis + env;
        const float lt = max(tot.r, max(tot.g, tot.b));
        outColor.a = cover * (1.0 - clamp(le / max(lt, 1e-4), 0.0, 1.0));
    }
}
#ifdef PIXEL_IDS
#include "pixel_ids.glsl"
#endif
