uniform sampler2DArray uBaseColorTextures;
uniform int uBaseColorLayerCount;
uniform int uFirstMaskedLayer;

vec2 rtmTextureUV(int vertex) {
    return vec2(rtmFetch(uVertPos, vertex).w, rtmFetch(uVertAttr, vertex).w);
}

bool rtmTriangleIsOpaque(vec4 triangle, vec2 bary) {
    if (uFirstMaskedLayer >= uBaseColorLayerCount) return true;
    int layer = rtmMaterial(int(triangle.w)).baseColorTex;
    if (layer < uFirstMaskedLayer || layer >= uBaseColorLayerCount) return true;
    vec2 uv = rtmTextureUV(int(triangle.x)) * (1.0 - bary.x - bary.y) +
              rtmTextureUV(int(triangle.y)) * bary.x + rtmTextureUV(int(triangle.z)) * bary.y;
    return textureLod(uBaseColorTextures, vec3(uv, float(layer)), 0.0).a >= 0.5;
}

vec3 tracerBaseColor(RtmMaterial material, vec2 uv) {
    vec3 color = material.baseColor;
    if (material.baseColorTex >= 0 && material.baseColorTex < uBaseColorLayerCount)
        color *= textureLod(uBaseColorTextures, vec3(uv, float(material.baseColorTex)), 0.0).rgb;
    return clamp(color, 0.0, 1.0);
}
