#version 410 core
#include "tonemap.glsl"

in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uAccumulation;
uniform float uExposure;
uniform float uDivider;
uniform bool uTransparentBackground;

void main() {
    if (vUV.x < uDivider) discard;
    vec4 accumulation = texture(uAccumulation, vUV);
    if (uTransparentBackground) {
        float coverage = clamp(accumulation.a, 0.0, 1.0);
        if (coverage <= 0.0) discard;
        fragColor = vec4(displayColor(accumulation.rgb / coverage, uExposure), coverage);
    } else {
        fragColor = vec4(displayColor(accumulation.rgb, uExposure), 1.0);
    }
}
