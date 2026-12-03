#pragma once

#include <vector>

#include "core/gl.h"
#include "scene/scene.h"

namespace rtm {

class TracerBaseColorTextures {
public:
    TracerBaseColorTextures() = default;
    ~TracerBaseColorTextures();
    TracerBaseColorTextures(const TracerBaseColorTextures&) = delete;
    TracerBaseColorTextures& operator=(const TracerBaseColorTextures&) = delete;

    void load(const Scene& scene);
    // Remap a copy of the loaded scene with the same material order.
    void remapMaterials(Scene& traceScene) const;
    GLuint texture() const { return texture_; }
    int layerCount() const { return layerCount_; }
    int firstMaskedLayer() const { return firstMaskedLayer_; }
    GLuint normalTexture() const { return normalTexture_; }
    int normalLayerCount() const { return normalLayerCount_; }

private:
    void loadNormals(const Scene& scene, int maxLayers, std::vector<unsigned char>& pixels);
    GLuint texture_ = 0;
    int layerCount_ = 0;
    int firstMaskedLayer_ = 0;
    std::vector<int> layersByMaterial_;
    GLuint normalTexture_ = 0;
    int normalLayerCount_ = 0;
    std::vector<int> normalsByMaterial_;
};

}  // namespace rtm
