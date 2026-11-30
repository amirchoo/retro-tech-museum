#include "raster/raster_renderer.h"

#include <glm/gtc/matrix_inverse.hpp>

namespace rtm {

RasterRenderer::RasterRenderer()
    : shader_("raster_basic.vert", "raster_basic.frag") {}

bool RasterRenderer::reloadShaders() {
    return shader_.reload();
}

void RasterRenderer::render(const Scene& scene,
                            const std::vector<GpuMesh>& meshes,
                            const glm::mat4& view,
                            const glm::mat4& projection,
                            const glm::vec3& cameraPosition,
                            const SpotLight& light,
                            float exposure) {
    shader_.use();
    shader_.set("uView", view);
    shader_.set("uProj", projection);
    shader_.set("uCameraPos", cameraPosition);
    shader_.set("uExposure", exposure);

    shader_.set("uBaseColorMap", 0);
    shader_.set("uMetalRoughMap", 1);
    shader_.set("uRoughnessMap", 2);
    shader_.set("uMetallicMap", 3);
    shader_.set("uNormalMap", 4);
    shader_.set("uAlphaMask", 5);

    light.apply(shader_);

    for (const Instance& instance : scene.instances) {
        const glm::mat4 model = instance.transform.matrix();

        shader_.set("uModel", model);
        shader_.set("uNormalMatrix", glm::mat3(glm::transpose(glm::inverse(model))));

        const Mesh& mesh = scene.meshes[static_cast<std::size_t>(instance.mesh)];
        const GpuMesh& gpuMesh = meshes[static_cast<std::size_t>(instance.mesh)];

        for (const SubMesh& subMesh : mesh.submeshes) {
            const Material& material =
                scene.materials[static_cast<std::size_t>(subMesh.material)];

            GLuint baseColorTexture = textures_.white();
            bool hasBaseColorTexture = false;

            if (material.baseColorTex >= 0 &&
                static_cast<std::size_t>(material.baseColorTex) < scene.texturePaths.size()) {
                baseColorTexture = textures_.load(
                    scene.texturePaths[static_cast<std::size_t>(material.baseColorTex)],
                    TextureKind::BaseColor);
                hasBaseColorTexture = true;
            }

            GLuint metalRoughTexture = textures_.metalRough();
            bool hasMetalRoughTexture = false;

            if (material.metalRoughTex >= 0 &&
                static_cast<std::size_t>(material.metalRoughTex) < scene.texturePaths.size()) {
                metalRoughTexture = textures_.load(
                    scene.texturePaths[static_cast<std::size_t>(material.metalRoughTex)],
                    TextureKind::MetalRough);
                hasMetalRoughTexture = metalRoughTexture != textures_.metalRough();
            }

            shader_.set("uBaseColor", material.baseColor);
            shader_.set("uMetallic", material.metallic);
            shader_.set("uRoughness", material.roughness);
            shader_.set("uEmission", material.emission);
            shader_.set("uHasBaseColorMap", hasBaseColorTexture ? 1 : 0);
            shader_.set("uHasMetalRoughMap", hasMetalRoughTexture ? 1 : 0);

            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, baseColorTexture);

            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, metalRoughTexture);

            const auto bindLinearMap = [&](int index, GLenum unit, const char* hasMap) {
                const bool valid = index >= 0 && static_cast<size_t>(index) < scene.texturePaths.size();
                glActiveTexture(unit);
                const GLuint texture = valid ? textures_.load(scene.texturePaths[index], TextureKind::MetalRough)
                                             : textures_.metalRough();
                shader_.set(hasMap, valid && texture != textures_.metalRough() ? 1 : 0);
                glBindTexture(GL_TEXTURE_2D, texture);
            };
            bindLinearMap(material.roughnessTex, GL_TEXTURE2, "uHasRoughnessMap");
            bindLinearMap(material.metallicTex, GL_TEXTURE3, "uHasMetallicMap");
            bindLinearMap(material.normalTex, GL_TEXTURE4, "uHasNormalMap");
            bindLinearMap(material.alphaMaskTex, GL_TEXTURE5, "uHasAlphaMask");
            gpuMesh.drawSubMesh(subMesh);
        }
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

}  // namespace rtm