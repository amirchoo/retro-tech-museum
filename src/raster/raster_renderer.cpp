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
                hasMetalRoughTexture = true;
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

            gpuMesh.drawSubMesh(subMesh);
        }
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

}  // namespace rtm