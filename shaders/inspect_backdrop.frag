#version 410 core

in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uGallery;

void main() {
    vec2 stepUV = 2.0 / vec2(textureSize(uGallery, 0));
    vec3 color = texture(uGallery, vUV).rgb * 4.0;
    for (int i = 0; i < 8; ++i) {
        float angle = float(i) * 0.78539816;
        vec2 offset = vec2(cos(angle), sin(angle)) * stepUV;
        color += 2.0 * texture(uGallery, vUV + offset).rgb;
        color += texture(uGallery, vUV + 2.0 * offset).rgb;
    }
    fragColor = vec4(color * (0.70 / 28.0), 1.0);
}
