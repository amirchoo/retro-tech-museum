// Raster-only light list: the gallery's hanging lamps + the visitor's flashlight.
// The path tracer still uses the single light in lighting.glsl (see docs/TRACER_TODO.md).
// Keep RTM_MAX_RASTER_LIGHTS in sync with kMaxRasterLights in raster_renderer.cpp.
#define RTM_MAX_RASTER_LIGHTS 16

uniform int   uLightCount;
uniform vec3  uLightPos[RTM_MAX_RASTER_LIGHTS];
uniform vec3  uLightDir[RTM_MAX_RASTER_LIGHTS];
uniform vec3  uLightColor[RTM_MAX_RASTER_LIGHTS];   // colour * intensity
uniform float uCosInner[RTM_MAX_RASTER_LIGHTS];
uniform float uCosOuter[RTM_MAX_RASTER_LIGHTS];
uniform float uAmbient;

// Irradiance at `position` from light i (inverse-square, smooth cone edge), and the
// direction towards the light in `toLight`.
vec3 spotIrradiance(int i, vec3 position, out vec3 toLight) {
    vec3 fromLight = position - uLightPos[i];
    float distance2 = max(dot(fromLight, fromLight), 1e-6);
    fromLight *= inversesqrt(distance2);
    toLight = -fromLight;
    float cosAngle = dot(fromLight, uLightDir[i]);
    float cone = smoothstep(uCosOuter[i], uCosInner[i], cosAngle);
    return uLightColor[i] * cone * max(cosAngle, 0.0) / distance2;
}
