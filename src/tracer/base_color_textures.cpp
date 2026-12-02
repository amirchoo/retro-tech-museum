#include "tracer/base_color_textures.h"

#include <algorithm>
#include <cstdio>
#include <memory>

#include <stb_image.h>

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <deprecated/stb_image_resize2.h>

#include "core/shader.h"

namespace rtm {

namespace {
constexpr int kLayerSize = 512;
constexpr size_t kLayerBytes = static_cast<size_t>(kLayerSize) * kLayerSize * 4;
}  // namespace

TracerBaseColorTextures::~TracerBaseColorTextures() { glDeleteTextures(1, &texture_); }

void TracerBaseColorTextures::load(const Scene& scene) {
    layersByPath_.assign(scene.texturePaths.size(), -1);
    std::vector<bool> referenced(scene.texturePaths.size(), false);
    for (const Material& material : scene.materials) {
        if (material.baseColorTex >= 0 && static_cast<size_t>(material.baseColorTex) < referenced.size())
            referenced[material.baseColorTex] = true;
    }

    GLint maxLayers = 0;
    glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
    std::vector<unsigned char> pixels;
    int layers = 0;
    stbi_set_flip_vertically_on_load(1);
    for (size_t index = 0; index < referenced.size(); ++index) {
        if (!referenced[index] || scene.texturePaths[index].empty()) continue;
        if (layers == maxLayers) {
            std::fprintf(stderr, "[tracer] texture array reached its %d-layer GPU limit\n", maxLayers);
            break;
        }
        const std::string path = assetPath(scene.texturePaths[index]);
        int width = 0, height = 0;
        const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> image(
            stbi_load(path.c_str(), &width, &height, nullptr, 4), &stbi_image_free);
        if (!image) {
            std::fprintf(stderr, "[tracer] cannot load base colour: %s\n", path.c_str());
            continue;
        }

        const size_t start = pixels.size();
        pixels.resize(start + kLayerBytes);
        if (!stbir_resize_uint8_srgb(image.get(), width, height, 0, pixels.data() + start,
                                      kLayerSize, kLayerSize, 0, STBIR_RGBA_NO_AW)) {
            std::fprintf(stderr, "[tracer] cannot resize base colour: %s\n", path.c_str());
            pixels.resize(start);
            continue;
        }
        layersByPath_[index] = layers++;
    }
    stbi_set_flip_vertically_on_load(0);

    GLuint replacement = 0;
    if (layers > 0) {
        GLint previous = 0, uploadedLayers = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &previous);
        glGenTextures(1, &replacement);
        glBindTexture(GL_TEXTURE_2D_ARRAY, replacement);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_SRGB8_ALPHA8, kLayerSize, kLayerSize,
                     layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_DEPTH, &uploadedLayers);
        glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(previous));
        if (uploadedLayers != layers) {
            std::fprintf(stderr, "[tracer] could not upload base-colour texture array\n");
            glDeleteTextures(1, &replacement);
            replacement = 0;
            layers = 0;
            std::fill(layersByPath_.begin(), layersByPath_.end(), -1);
        }
    }

    glDeleteTextures(1, &texture_);
    texture_ = replacement;
    layerCount_ = layers;
    if (layers > 0) std::printf("[tracer] loaded %d base-colour layers (%dx%d)\n", layers, kLayerSize, kLayerSize);
}

void TracerBaseColorTextures::remapMaterials(Scene& traceScene) const {
    for (Material& material : traceScene.materials) {
        const int path = material.baseColorTex;
        material.baseColorTex = path >= 0 && static_cast<size_t>(path) < layersByPath_.size() ? layersByPath_[path] : -1;
        material.normalTex = -1;
    }
    // Indices in this copy now refer to array layers. packScene sees no file paths
    // to pre-tint with their average colours, so the original material tint is kept.
    traceScene.texturePaths.clear();
}

}  // namespace rtm
