uniform sampler2DArray uBaseColorTextures;
uniform int uBaseColorLayerCount;

vec3 tracerBaseColor(RtmMaterial material, vec2 uv) {
    vec3 color = material.baseColor;
    if (material.baseColorTex >= 0 && material.baseColorTex < uBaseColorLayerCount)
        color *= textureLod(uBaseColorTextures, vec3(uv, float(material.baseColorTex)), 0.0).rgb;
    return clamp(color, 0.0, 1.0);
}
