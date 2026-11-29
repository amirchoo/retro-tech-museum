#include "raster/texture_cache.h"

#include <cstdio>

#include <stb_image.h>

#include "core/shader.h"

namespace rtm {

namespace {

GLint internalFormat(TextureKind kind) {
    return kind == TextureKind::BaseColor ? GL_SRGB8_ALPHA8 : GL_RGBA8;
}

}  // namespace

TextureCache::TextureCache() {
    const unsigned char whitePixels[] = {255, 255, 255, 255};
    const unsigned char metalRoughPixels[] = {255, 255, 255, 255};

    white_ = createFallback(whitePixels);
    metalRough_ = createFallback(metalRoughPixels);
}

TextureCache::~TextureCache() {
    for (const auto& pair : textures_) {
        if (pair.second.texture != 0) glDeleteTextures(1, &pair.second.texture);
    }

    if (white_ != 0) glDeleteTextures(1, &white_);
    if (metalRough_ != 0) glDeleteTextures(1, &metalRough_);
}

std::string TextureCache::makeKey(const std::string& path, TextureKind kind) {
    return path + (kind == TextureKind::BaseColor ? "|base" : "|metal-rough");
}

GLuint TextureCache::createFallback(const unsigned char* pixels) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);

    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGBA8,
        1,
        1,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        pixels);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

GLuint TextureCache::load(const std::string& relativePath, TextureKind kind) {
    if (relativePath.empty()) {
        return kind == TextureKind::BaseColor ? white_ : metalRough_;
    }

    const std::string key = makeKey(relativePath, kind);
    const auto found = textures_.find(key);
    if (found != textures_.end()) return found->second.texture;

    const GLuint texture = loadImage(relativePath, kind);
    textures_.emplace(key, Entry{texture});
    return texture;
}

GLuint TextureCache::loadImage(const std::string& relativePath, TextureKind kind) {
    const std::string path = assetPath(relativePath);

    int width = 0;
    int height = 0;
    int channels = 0;

    // Scene UVs use the conventional bottom-left origin.
    stbi_set_flip_vertically_on_load(1);
    unsigned char* pixels = stbi_load(path.c_str(), &width, &height, &channels, 4);
    stbi_set_flip_vertically_on_load(0);

    if (pixels == nullptr || width <= 0 || height <= 0) {
        std::fprintf(stderr, "[raster] cannot load texture: %s\n", path.c_str());
        if (pixels != nullptr) stbi_image_free(pixels);
        return kind == TextureKind::BaseColor ? white_ : metalRough_;
    }

    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);

    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        internalFormat(kind),
        width,
        height,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        pixels);

    glGenerateMipmap(GL_TEXTURE_2D);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(pixels);

    std::printf("[raster] loaded texture %s (%dx%d, %d channels)\n",
                path.c_str(), width, height, channels);

    return texture;
}

}  // namespace rtm