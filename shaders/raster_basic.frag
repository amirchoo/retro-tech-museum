#version 410 core
// Raster PBR with optional maps from the exhibit materials.
#include "pbr.glsl"
#include "raster_lights.glsl"
#include "tonemap.glsl"

in vec3 vWorldPos;
in vec3 vLocalPos;

#include "arcade_screen.glsl"
uniform int uMaterialIndex;
in vec3 vNormal;
in vec2 vUV;
in vec4 vTangent;

uniform vec3 uCameraPos;
uniform float uExposure;

uniform vec3 uBaseColor;
uniform float uMetallic;
uniform float uRoughness;
uniform vec3 uEmission;
uniform bool uIsBulb;
uniform sampler2D uBaseColorMap;
uniform sampler2D uMetalRoughMap;
uniform sampler2D uRoughnessMap;
uniform sampler2D uMetallicMap;
uniform sampler2D uNormalMap;
uniform sampler2D uAlphaMask;
uniform bool uHasBaseColorMap;
uniform bool uHasMetalRoughMap;
uniform bool uHasRoughnessMap;
uniform bool uHasMetallicMap;
uniform bool uHasNormalMap;
uniform bool uHasAlphaMask;

// Environment probe (captured room cubemap). uOutputLinear = capture pass: write HDR radiance.
uniform samplerCube uEnvMap;
uniform bool uHasEnvMap;
uniform bool uOutputLinear;
uniform vec3 uEnvProbePos;
uniform vec3 uEnvBoxMin;
uniform vec3 uEnvBoxMax;
uniform float uEnvMaxLod;
uniform vec3 uEnvSh[9];  // order-2 SH of the probe radiance

// Cosine-convolved SH irradiance / PI = the radiance a white Lambertian surface reflects.
vec3 shDiffuse(vec3 n) {
    const float c1 = 0.429043, c2 = 0.511664, c3 = 0.743125, c4 = 0.886227, c5 = 0.247708;
    vec3 e = c4 * uEnvSh[0]
           + 2.0 * c2 * (uEnvSh[1] * n.y + uEnvSh[2] * n.z + uEnvSh[3] * n.x)
           + c3 * uEnvSh[6] * n.z * n.z - c5 * uEnvSh[6]
           + 2.0 * c1 * (uEnvSh[4] * n.x * n.y + uEnvSh[5] * n.y * n.z + uEnvSh[7] * n.x * n.z)
           + c1 * uEnvSh[8] * (n.x * n.x - n.y * n.y);
    return max(e, vec3(0.0)) / PI;
}

// Parallax correction: intersect the ray with the probe box and look up the hit direction
// from the probe, so reflections of a box room land on the right walls.
vec3 boxProject(vec3 position, vec3 dir) {
    vec3 safeDir = mix(dir, vec3(1e-5), lessThan(abs(dir), vec3(1e-5)));
    vec3 tMax = max((uEnvBoxMax - position) / safeDir, (uEnvBoxMin - position) / safeDir);
    float t = min(min(tMax.x, tMax.y), tMax.z);
    return t > 0.0 ? position + dir * t - uEnvProbePos : dir;
}

// Karis' analytic fit of the split-sum environment BRDF (no lookup texture).
vec3 envBrdfApprox(vec3 f0, float roughness, float noV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * noV)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    return f0 * ab.x + ab.y;
}

out vec4 fragColor;

void main() {
    if (uHasAlphaMask && texture(uAlphaMask, vUV).r < 0.5) discard;
    vec3 n = normalize(vNormal);
    vec3 V = normalize(uCameraPos - vWorldPos);
    if (uHasNormalMap && abs(vTangent.w) > 0.5) {
        vec3 t = normalize(vTangent.xyz - n * dot(n, vTangent.xyz));
        vec3 b = cross(n, t) * sign(vTangent.w);
        n = normalize(mat3(t, b, n) * (texture(uNormalMap, vUV).xyz * 2.0 - 1.0));
    }
    if (dot(n, V) < 0.0) n = -n;
    vec3 baseColor = uBaseColor;
    float roughness = uRoughness;
    float metallic = uMetallic;
    if (uHasBaseColorMap) baseColor *= texture(uBaseColorMap, vUV).rgb;
    if (uHasMetalRoughMap) {
        vec3 packedMaterial = texture(uMetalRoughMap, vUV).rgb;
        roughness = packedMaterial.g;
        metallic = packedMaterial.b;
    }
    if (uHasRoughnessMap) roughness = texture(uRoughnessMap, vUV).r;
    if (uHasMetallicMap) metallic = texture(uMetallicMap, vUV).r;
    vec3 direct = vec3(0.0);
    for (int i = 0; i < RTM_MAX_RASTER_LIGHTS; ++i) {
        if (i >= uLightCount) break;
        vec3 L;
        vec3 irradiance = spotIrradiance(i, vWorldPos, L);
        if (max(irradiance.r, max(irradiance.g, irradiance.b)) > 0.0) {
            direct += evaluatePbr(baseColor, metallic, roughness, n, V, L) * max(dot(n, L), 0.0) * irradiance;
        }

        // Near-field omnidirectional bulb glow onto the surrounding fixture (inside of lampshade)
        vec3 toLamp = uLightPos[i] - vWorldPos;
        float d2 = dot(toLamp, toLamp);
        if (d2 < 0.16) {
            float d = sqrt(d2);
            vec3 lampDir = toLamp / max(d, 1e-4);
            float atten = smoothstep(0.40, 0.04, d) / (d2 * 6.0 + 0.05);
            float nDotL = max(dot(n, lampDir), 0.0);
            vec3 bulbLight = uLightColor[i] * 0.22 * atten;
            direct += evaluatePbr(baseColor, metallic, roughness, n, V, lampDir) * nDotL * bulbLight;
        }
    }
    vec3 ambient = baseColor * uAmbient;
    if (uHasEnvMap) {
        // Diffuse: SH irradiance from the probe (one bounce of the room's light).
        // Specular: blur level grows with roughness; brass and glossy wood pick up the room.
        float noV = clamp(dot(n, V), 1e-4, 1.0);
        vec3 f0 = mix(vec3(0.04), baseColor, metallic);
        vec3 irradiance = shDiffuse(n);
        vec3 R = boxProject(vWorldPos, reflect(-V, n));
        vec3 prefiltered = textureLod(uEnvMap, R, roughness * (uEnvMaxLod - 1.0)).rgb;
        vec3 specularWeight = envBrdfApprox(f0, roughness, noV);
        ambient = (1.0 - metallic) * baseColor * irradiance + prefiltered * specularWeight;
    }

    vec3 emission = uEmission;
    if (uIsBulb) {
        // Flat, uniform bright white emission so the flat polygon disc itself glows solidly like a light source
        emission = vec3(25.0);
    } else if (dot(uEmission, vec3(1.0)) > 0.0) {
        float noV = clamp(dot(n, V), 0.0, 1.0);
        float limb = pow(1.0 - noV, 3.0);
        emission = uEmission + uEmission * limb * 0.5;
    }

    vec3 color = ambient + direct + emission;
    vec3 display = displayColor(color, uExposure);
    vec2 tube;
    float falloff, imageMask;
    if (uMaterialIndex == uArcadeMaterial && arcadeGlass(vLocalPos, tube, falloff, imageMask)) {
        vec2 uv = tube * 0.5 + 0.5;
        float scanY = uv.y * 150.0;
        float scan = 1.0 - 0.08 * (1.0 - smoothstep(0.25, 0.65, fwidth(scanY))) *
                           (0.5 + 0.5 * cos(6.2831853 * scanY));
        vec3 phosphor = texture(uArcadeScreen, uv).rgb * scan * falloff;
        // Retain a little of the lit glass and its surface texture over the signal.
        vec3 reflection = min(display, vec3(0.55)) * 0.14;
        display = mix(vec3(0.018, 0.022, 0.030), phosphor, imageMask) + reflection;
    }
    fragColor = uOutputLinear ? vec4(color, 1.0) : vec4(display, 1.0);
}
