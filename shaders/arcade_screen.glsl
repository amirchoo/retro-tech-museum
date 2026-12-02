// Shape and image mapping of the glass face in the bundled arcade OBJ.
uniform sampler2D uArcadeScreen;
uniform int uArcadeMaterial;

bool arcadeGlass(vec3 localPosition, out vec2 tube, out float falloff, out float mask) {
    float y = (localPosition.y - 0.94082) / 0.61306;
    float glassZ = mix(-0.32833, -0.06584, y);
    vec2 glassUV = vec2((0.27843 - localPosition.x) / 0.55686, y);
    if (abs(localPosition.z - glassZ) >= 0.0035 ||
        any(lessThan(glassUV, vec2(0.0))) || any(greaterThan(glassUV, vec2(1.0)))) return false;
    vec2 centered = glassUV * 2.0 - 1.0;
    float radius = dot(centered, centered);
    tube = centered * (1.0 + 0.06 * radius);
    falloff = 1.0 - 0.22 * radius;
    mask = 1.0 - smoothstep(0.94, 1.02, max(abs(tube.x), abs(tube.y)));
    return true;
}
