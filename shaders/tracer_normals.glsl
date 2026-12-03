uniform sampler2DArray uNormalTextures;
uniform int uNormalLayerCount;

vec3 tracerNormal(RtmSurface surface, RtmHit hit, int layer) {
    if (layer < 0 || layer >= uNormalLayerCount) return surface.normal;

    vec3 indices = rtmFetch(uTriangles, hit.tri).xyz;
    vec4 p0 = rtmFetch(uVertPos, int(indices.x));
    vec4 p1 = rtmFetch(uVertPos, int(indices.y));
    vec4 p2 = rtmFetch(uVertPos, int(indices.z));
    vec4 a0 = rtmFetch(uVertAttr, int(indices.x));
    vec4 a1 = rtmFetch(uVertAttr, int(indices.y));
    vec4 a2 = rtmFetch(uVertAttr, int(indices.z));
    vec2 uv1 = vec2(p1.w - p0.w, a1.w - a0.w);
    vec2 uv2 = vec2(p2.w - p0.w, a2.w - a0.w);
    float uvDet = uv1.x * uv2.y - uv1.y * uv2.x;
    if (abs(uvDet) < 1e-10) return surface.normal;

    // Build the tangent frame from the same positions and UVs used for the hit.
    vec3 e1 = p1.xyz - p0.xyz;
    vec3 e2 = p2.xyz - p0.xyz;
    vec3 localNormal = a0.xyz * (1.0 - hit.bary.x - hit.bary.y) + a1.xyz * hit.bary.x + a2.xyz * hit.bary.y;
    if (dot(localNormal, localNormal) < 1e-12) return surface.normal;
    localNormal = normalize(localNormal);
    vec3 tangent = (e1 * uv2.y - e2 * uv1.y) * sign(uvDet);
    tangent -= localNormal * dot(localNormal, tangent);
    if (dot(tangent, tangent) < 1e-20) return surface.normal;
    tangent = normalize(tangent);
    vec3 bitangent = cross(localNormal, tangent);
    vec3 uvBitangent = (e2 * uv1.x - e1 * uv2.x) * sign(uvDet);
    if (dot(bitangent, uvBitangent) < 0.0) bitangent = -bitangent;

    vec3 mapNormal = textureLod(uNormalTextures, vec3(surface.uv, float(layer)), 0.0).rgb * 2.0 - 1.0;
    vec3 mappedLocal = mat3(tangent, bitangent, localNormal) * mapNormal;
    if (dot(mappedLocal, mappedLocal) < 1e-12) return surface.normal;

    // The stored inverse transform rows form the normal matrix as columns.
    int transform = hit.instance * 4;
    mat3 normalToWorld = mat3(rtmFetch(uInstances, transform).xyz,
                             rtmFetch(uInstances, transform + 1).xyz,
                             rtmFetch(uInstances, transform + 2).xyz);
    vec3 mappedNormal = normalize(normalToWorld * mappedLocal);
    if (dot(normalToWorld * localNormal, surface.normal) < 0.0) mappedNormal = -mappedNormal;
    return dot(mappedNormal, surface.geomNormal) > 0.0 ? mappedNormal : surface.normal;
}
