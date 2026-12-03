#include "tracer/base_color_textures.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>

#include <stb_image.h>

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <deprecated/stb_image_resize2.h>

#include "core/shader.h"

namespace rtm {

namespace {
constexpr int kLayerSize = 512;
constexpr size_t kLayerBytes = static_cast<size_t>(kLayerSize) * kLayerSize * 4;

int validPath(const Scene& scene, int index) {
    if (index < 0 || static_cast<size_t>(index) >= scene.texturePaths.size() || scene.texturePaths[index].empty())
        return -1;
    return index;
}

bool resizeImage(const Scene& scene, int index, bool srgb, unsigned char* pixels) {
    if (index < 0) return false;
    const std::string path = assetPath(scene.texturePaths[index]);
    int width = 0, height = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> image(
        stbi_load(path.c_str(), &width, &height, nullptr, 4), &stbi_image_free);
    if (!image) {
        std::fprintf(stderr, "[tracer] cannot load texture: %s\n", path.c_str());
        return false;
    }
    auto resize = srgb ? stbir_resize_uint8_srgb : stbir_resize_uint8_linear;
    if (resize(image.get(), width, height, 0, pixels, kLayerSize, kLayerSize, 0, STBIR_RGBA_NO_AW)) return true;
    std::fprintf(stderr, "[tracer] cannot resize texture: %s\n", path.c_str());
    return false;
}
}  // namespace

TracerBaseColorTextures::~TracerBaseColorTextures() { glDeleteTextures(1, &texture_); }

void TracerBaseColorTextures::load(const Scene& scene) {
    using LayerSources = std::pair<int, int>;
    std::vector<LayerSources> materialSources;
    materialSources.reserve(scene.materials.size());
    std::map<LayerSources, int> layersBySource;
    for (const Material& material : scene.materials) {
        const LayerSources sources{validPath(scene, material.baseColorTex), validPath(scene, material.alphaMaskTex)};
        materialSources.push_back(sources);
        if (sources.first >= 0 || sources.second >= 0) layersBySource.emplace(sources, -1);
    }

    GLint maxLayers = 0;
    glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
    std::vector<unsigned char> pixels;
    std::vector<unsigned char> maskPixels(kLayerBytes);
    int layers = 0;
    int firstMaskedLayer = 0;
    stbi_set_flip_vertically_on_load(1);
    for (const bool masked : {false, true}) {
        if (masked) firstMaskedLayer = layers;
        for (auto& [sources, layer] : layersBySource) {
            if ((sources.second >= 0) != masked) continue;
            if (layers == maxLayers) {
                std::fprintf(stderr, "[tracer] texture array reached its %d-layer GPU limit\n", maxLayers);
                break;
            }
            const size_t start = pixels.size();
            pixels.resize(start + kLayerBytes);
            auto* rgba = pixels.data() + start;
            const bool colorLoaded = resizeImage(scene, sources.first, true, rgba);
            const bool maskLoaded = resizeImage(scene, sources.second, false, maskPixels.data());
            if (!colorLoaded && !maskLoaded) {
                pixels.resize(start);
                continue;
            }
            if (!colorLoaded) std::fill_n(rgba, kLayerBytes, 255);
            // Raster samples the opacity texture's red channel. sRGB array alpha stays linear.
            for (size_t i = 0; i < kLayerBytes; i += 4) rgba[i + 3] = maskLoaded ? maskPixels[i] : 255;
            layer = layers++;
        }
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
        }
    }

    glDeleteTextures(1, &texture_);
    texture_ = replacement;
    layerCount_ = layers;
    firstMaskedLayer_ = std::min(firstMaskedLayer, layers);
    layersByMaterial_.assign(materialSources.size(), -1);
    if (layers > 0) {
        for (size_t i = 0; i < materialSources.size(); ++i) {
            const auto layer = layersBySource.find(materialSources[i]);
            if (layer != layersBySource.end()) layersByMaterial_[i] = layer->second;
        }
        std::printf("[tracer] loaded %d base-colour layers (%d with opacity masks, %dx%d)\n",
                    layers, layers - firstMaskedLayer_, kLayerSize, kLayerSize);
    }
}

void TracerBaseColorTextures::remapMaterials(Scene& traceScene) const {
    for (size_t i = 0; i < traceScene.materials.size(); ++i) {
        Material& material = traceScene.materials[i];
        material.baseColorTex = i < layersByMaterial_.size() ? layersByMaterial_[i] : -1;
        material.normalTex = -1;
    }
    // Indices in this copy now refer to array layers. packScene sees no file paths
    // to pre-tint with their average colours, so the original material tint is kept.
    traceScene.texturePaths.clear();
}

}  // namespace rtm
