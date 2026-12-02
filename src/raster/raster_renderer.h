#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "core/mesh_gpu.h"
#include "core/shader.h"
#include "scene/lights.h"
#include "scene/scene.h"
#include "raster/texture_cache.h"

namespace rtm {

class RasterRenderer {
public:
    RasterRenderer();
    ~RasterRenderer();

    RasterRenderer(const RasterRenderer&) = delete;
    RasterRenderer& operator=(const RasterRenderer&) = delete;

    bool ok() const { return shader_.ok(); }

    bool reloadShaders();

    // Re-capture the environment cubemap before the next frame. Call when the scene, its
    // instances or materials change. Light changes are detected automatically.
    void invalidateEnvironment() { envDirty_ = true; }

    void render(const Scene& scene,
                const std::vector<GpuMesh>& meshes,
                const glm::mat4& view,
                const glm::mat4& projection,
                const glm::vec3& cameraPosition,
                const SpotLight& light,
                float exposure,
                const Instance* only = nullptr,
                GLuint arcadeScreen = 0,
                int arcadeMaterial = -1);

    // Multi-light version. `lights` are the static lights (gallery lamps): they light the scene
    // and the environment capture. `flashlight` (optional) only lights the final image, so moving
    // the camera never forces a re-capture. Ambient comes from lights[0].ambient.
    void render(const Scene& scene,
                const std::vector<GpuMesh>& meshes,
                const glm::mat4& view,
                const glm::mat4& projection,
                const glm::vec3& cameraPosition,
                const std::vector<SpotLight>& lights,
                const SpotLight* flashlight,
                float exposure,
                const Instance* only = nullptr,
                GLuint arcadeScreen = 0,
                int arcadeMaterial = -1);

    std::size_t loadedTextureCount() const {
        return textures_.loadedCount();
    }

private:
    // Renders the scene from the centre of its bounds into envCube_ (linear HDR, mipmapped).
    void captureEnvironment(const Scene& scene, const std::vector<GpuMesh>& meshes,
                            const std::vector<SpotLight>& lights);
    void applyLights(const std::vector<SpotLight>& lights, const SpotLight* extra);
    void projectEnvironmentToSh();
    void drawScene(const Scene& scene, const std::vector<GpuMesh>& meshes,
                   const Instance* only = nullptr);

    Shader shader_;
    TextureCache textures_;

    // Environment probe: one cubemap captured at the scene centre, box-projected onto the
    // scene bounds in the shader (the hallway is a box, so reflections line up with the walls).
    GLuint envCube_ = 0, envFbo_ = 0, envDepth_ = 0;
    int envMaxLod_ = 0;
    bool envDirty_ = true;
    std::vector<SpotLight> envLights_;
    glm::vec3 envProbePos_{0.0f}, envBoxMin_{0.0f}, envBoxMax_{0.0f};
    glm::vec3 envSh_[9] = {};  // order-2 SH of the probe radiance, for diffuse irradiance
};

}  // namespace rtm
