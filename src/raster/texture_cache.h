#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>

#include "core/gl.h"

namespace rtm {

enum class TextureKind {
    BaseColor,
    MetalRough
};

class TextureCache {
public:
    TextureCache();
    ~TextureCache();

    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    GLuint load(const std::string& relativePath, TextureKind kind);

    GLuint white() const { return white_; }
    GLuint metalRough() const { return metalRough_; }

    std::size_t loadedCount() const { return textures_.size(); }

private:
    struct Entry {
        GLuint texture = 0;
    };

    static std::string makeKey(const std::string& path, TextureKind kind);
    GLuint loadImage(const std::string& relativePath, TextureKind kind);
    GLuint createFallback(const unsigned char* pixels);

    std::unordered_map<std::string, Entry> textures_;
    GLuint white_ = 0;
    GLuint metalRough_ = 0;
};

}  // namespace rtm