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

    bool ok() const { return shader_.ok(); }

    bool reloadShaders();

    void render(const Scene& scene,
                const std::vector<GpuMesh>& meshes,
                const glm::mat4& view,
                const glm::mat4& projection,
                const glm::vec3& cameraPosition,
                const SpotLight& light,
                float exposure);

    std::size_t loadedTextureCount() const {
        return textures_.loadedCount();
    }

private:
    Shader shader_;
    TextureCache textures_;
};

}  // namespace rtm