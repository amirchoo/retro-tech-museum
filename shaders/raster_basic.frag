#version 410 core
// Raster PBR with optional maps from the exhibit materials.
#include "pbr.glsl"
#include "lighting.glsl"
#include "tonemap.glsl"

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
in vec4 vTangent;

uniform vec3 uCameraPos;
uniform float uExposure;

uniform vec3 uBaseColor;
uniform float uMetallic;
uniform float uRoughness;
uniform vec3 uEmission;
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

out vec4 fragColor;

void main() {
    if (uHasAlphaMask && texture(uAlphaMask, vUV).r < 0.5) discard;
    vec3 n = normalize(vNormal);
    vec3 L = normalize(uLightPos - vWorldPos);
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
    vec3 f = evaluatePbr(baseColor, metallic, roughness, n, V, L);
    vec3 color = baseColor * uAmbient + f * max(dot(n, L), 0.0) * pointLightIrradiance(vWorldPos) + uEmission;
    fragColor = vec4(displayColor(color, uExposure), 1.0);
}
