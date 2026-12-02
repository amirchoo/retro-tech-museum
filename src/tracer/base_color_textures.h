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
    void remapMaterials(Scene& traceScene) const;
    GLuint texture() const { return texture_; }
    int layerCount() const { return layerCount_; }

private:
    GLuint texture_ = 0;
    int layerCount_ = 0;
    std::vector<int> layersByPath_;
};

}  // namespace rtm
