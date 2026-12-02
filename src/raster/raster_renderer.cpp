#include "raster/raster_renderer.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <glm/gtc/constants.hpp>

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace rtm {

namespace {

constexpr int kEnvSize = 256;          // cubemap face size; mips go down to 1x1
constexpr GLenum kEnvUnit = GL_TEXTURE6;
constexpr int kEnvUnitIndex = 6;
constexpr std::size_t kMaxRasterLights = 16;  // = RTM_MAX_RASTER_LIGHTS in raster_lights.glsl

}  // namespace

RasterRenderer::RasterRenderer()
    : shader_("raster_basic.vert", "raster_basic.frag") {
    // Seamless filtering across cube faces (core since 3.2) - otherwise blurry mips show seams.
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

    glGenTextures(1, &envCube_);
    glBindTexture(GL_TEXTURE_CUBE_MAP, envCube_);
    for (int face = 0; face < 6; ++face) {
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(face), 0, GL_RGBA16F,
                     kEnvSize, kEnvSize, 0, GL_RGBA, GL_FLOAT, nullptr);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    envMaxLod_ = static_cast<int>(std::log2(static_cast<float>(kEnvSize)));

    glGenRenderbuffers(1, &envDepth_);
    glBindRenderbuffer(GL_RENDERBUFFER, envDepth_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kEnvSize, kEnvSize);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glGenFramebuffers(1, &envFbo_);
}

RasterRenderer::~RasterRenderer() {
    if (envFbo_) glDeleteFramebuffers(1, &envFbo_);
    if (envDepth_) glDeleteRenderbuffers(1, &envDepth_);
    if (envCube_) glDeleteTextures(1, &envCube_);
}

bool RasterRenderer::reloadShaders() {
    envDirty_ = true;
    return shader_.reload();
}

void RasterRenderer::captureEnvironment(const Scene& scene, const std::vector<GpuMesh>& meshes,
                                        const std::vector<SpotLight>& lights) {
    // Probe box = bounds of the architecture (non-exhibit instances), e.g. the hallway shell.
    AABB box;
    for (const Instance& instance : scene.instances) {
        if (instance.exhibit) continue;
        box.grow(scene.meshes[static_cast<std::size_t>(instance.mesh)].bounds.transformed(instance.transform.matrix()));
    }
    if (!box.valid()) box = AABB{glm::vec3(-1.0f), glm::vec3(1.0f)};
    envBoxMin_ = box.min;
    envBoxMax_ = box.max;
    envProbePos_ = box.center();

    GLint previousFbo = 0;
    GLint previousViewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
    glGetIntegerv(GL_VIEWPORT, previousViewport);

    // Standard cubemap face orientations (+X, -X, +Y, -Y, +Z, -Z).
    const glm::vec3 dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const glm::vec3 ups[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
    const glm::mat4 proj = glm::perspective(glm::radians(90.0f), 1.0f, 0.02f, 100.0f);

    shader_.use();
    shader_.set("uProj", proj);
    shader_.set("uCameraPos", envProbePos_);
    shader_.set("uExposure", 1.0f);
    shader_.set("uArcadeMaterial", -1);
    shader_.set("uOutputLinear", 1);  // HDR radiance, no tonemap
    shader_.set("uHasEnvMap", 0);     // first bounce only: the probe must not sample itself
    applyLights(lights, nullptr);

    glBindFramebuffer(GL_FRAMEBUFFER, envFbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, envDepth_);
    glViewport(0, 0, kEnvSize, kEnvSize);
    for (int face = 0; face < 6; ++face) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(face), envCube_, 0);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        shader_.set("uView", glm::lookAt(envProbePos_, envProbePos_ + dirs[face], ups[face]));
        drawScene(scene, meshes);
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
    glViewport(previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);

    // Box-filtered mips stand in for a GGX prefilter: rougher surfaces read blurrier levels.
    glActiveTexture(kEnvUnit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, envCube_);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    projectEnvironmentToSh();
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    glActiveTexture(GL_TEXTURE0);

    envLights_ = lights;
    envDirty_ = false;
}

// Projects a small mip of the bound cubemap onto 9 SH coefficients (Ramamoorthi & Hanrahan).
// Gives proper cosine-weighted irradiance over the whole hemisphere for diffuse lighting.
void RasterRenderer::projectEnvironmentToSh() {
    constexpr int kLod = 3;  // 256 >> 3 = 32x32 per face: plenty for low-frequency irradiance
    const int size = std::max(1, kEnvSize >> kLod);
    std::vector<float> pixels(static_cast<std::size_t>(size * size * 4));
    for (glm::vec3& c : envSh_) c = glm::vec3(0.0f);
    float totalWeight = 0.0f;

    for (int face = 0; face < 6; ++face) {
        glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(face), kLod, GL_RGBA, GL_FLOAT, pixels.data());
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                // Texel centre in [-1, 1]; direction per the GL cubemap face convention.
                const float u = 2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(size) - 1.0f;
                const float v = 2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(size) - 1.0f;
                glm::vec3 d;
                switch (face) {
                    case 0: d = { 1.0f,   -v,   -u}; break;
                    case 1: d = {-1.0f,   -v,    u}; break;
                    case 2: d = {    u, 1.0f,    v}; break;
                    case 3: d = {    u,-1.0f,   -v}; break;
                    case 4: d = {    u,   -v, 1.0f}; break;
                    default: d = {  -u,   -v,-1.0f}; break;
                }
                const float len2 = glm::dot(d, d);
                const float weight = 1.0f / (len2 * std::sqrt(len2));  // texel solid angle (up to a constant)
                d = glm::normalize(d);
                const float* p = &pixels[static_cast<std::size_t>((y * size + x) * 4)];
                const glm::vec3 radiance = glm::max(glm::vec3(p[0], p[1], p[2]), glm::vec3(0.0f)) * weight;
                const float basis[9] = {
                    0.282095f,
                    0.488603f * d.y, 0.488603f * d.z, 0.488603f * d.x,
                    1.092548f * d.x * d.y, 1.092548f * d.y * d.z, 0.315392f * (3.0f * d.z * d.z - 1.0f),
                    1.092548f * d.x * d.z, 0.546274f * (d.x * d.x - d.y * d.y),
                };
                for (int k = 0; k < 9; ++k) envSh_[k] += radiance * basis[k];
                totalWeight += weight;
            }
        }
    }
    const float norm = 4.0f * glm::pi<float>() / totalWeight;
    for (glm::vec3& c : envSh_) c *= norm;
}

void RasterRenderer::applyLights(const std::vector<SpotLight>& lights, const SpotLight* extra) {
    std::size_t count = 0;
    auto add = [&](const SpotLight& l) {
        if (count >= kMaxRasterLights) return;
        const float inner = std::clamp(l.innerDeg, 0.0f, 89.8f);
        const float outer = std::clamp(l.outerDeg, inner + 0.1f, 89.9f);
        const std::string i = "[" + std::to_string(count) + "]";
        shader_.set(("uLightPos" + i).c_str(), l.position);
        shader_.set(("uLightDir" + i).c_str(), l.direction());
        shader_.set(("uLightColor" + i).c_str(), glm::max(l.color, glm::vec3(0)) * std::max(l.intensity, 0.0f));
        shader_.set(("uCosInner" + i).c_str(), std::cos(glm::radians(inner)));
        shader_.set(("uCosOuter" + i).c_str(), std::cos(glm::radians(outer)));
        ++count;
    };
    for (const SpotLight& l : lights) add(l);
    if (extra) add(*extra);
    shader_.set("uLightCount", static_cast<int>(count));
    shader_.set("uAmbient", lights.empty() ? 0.0f : std::max(lights.front().ambient, 0.0f));
}

void RasterRenderer::render(const Scene& scene,
                            const std::vector<GpuMesh>& meshes,
                            const glm::mat4& view,
                            const glm::mat4& projection,
                            const glm::vec3& cameraPosition,
                            const SpotLight& light,
                            float exposure,
                            const Instance* only,
                            GLuint arcadeScreen, int arcadeMaterial) {
    render(scene, meshes, view, projection, cameraPosition, std::vector<SpotLight>{light},
           nullptr, exposure, only, arcadeScreen, arcadeMaterial);
}

void RasterRenderer::render(const Scene& scene,
                            const std::vector<GpuMesh>& meshes,
                            const glm::mat4& view,
                            const glm::mat4& projection,
                            const glm::vec3& cameraPosition,
                            const std::vector<SpotLight>& lights,
                            const SpotLight* flashlight,
                            float exposure,
                            const Instance* only,
                            GLuint arcadeScreen, int arcadeMaterial) {
    shader_.use();
    shader_.set("uBaseColorMap", 0);
    shader_.set("uMetalRoughMap", 1);
    shader_.set("uRoughnessMap", 2);
    shader_.set("uMetallicMap", 3);
    shader_.set("uNormalMap", 4);
    shader_.set("uAlphaMask", 5);
    shader_.set("uEnvMap", kEnvUnitIndex);

    if (!only && (envDirty_ || lights != envLights_)) captureEnvironment(scene, meshes, lights);

    shader_.use();
    shader_.set("uView", view);
    shader_.set("uProj", projection);
    shader_.set("uCameraPos", cameraPosition);
    shader_.set("uExposure", exposure);
    shader_.set("uOutputLinear", 0);
    shader_.set("uArcadeMaterial", arcadeScreen ? arcadeMaterial : -1);
    shader_.set("uArcadeScreen", 7);
    shader_.set("uHasEnvMap", only ? 0 : 1);
    shader_.set("uEnvProbePos", envProbePos_);
    shader_.set("uEnvBoxMin", envBoxMin_);
    shader_.set("uEnvBoxMax", envBoxMax_);
    shader_.set("uEnvMaxLod", static_cast<float>(envMaxLod_));
    for (int k = 0; k < 9; ++k) {
        const std::string name = "uEnvSh[" + std::to_string(k) + "]";
        shader_.set(name.c_str(), envSh_[k]);
    }
    applyLights(lights, flashlight);

    glActiveTexture(kEnvUnit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, envCube_);

    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, arcadeScreen);
    drawScene(scene, meshes, only);

    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(kEnvUnit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void RasterRenderer::drawScene(const Scene& scene, const std::vector<GpuMesh>& meshes,
                               const Instance* only) {
    for (const Instance& instance : scene.instances) {
        if (only && &instance != only) continue;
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

            shader_.set("uMaterialIndex", subMesh.material);
            shader_.set("uBaseColor", material.baseColor);
            shader_.set("uMetallic", material.metallic);
            shader_.set("uRoughness", material.roughness);
            shader_.set("uEmission", material.emission);
            shader_.set("uIsBulb", material.name == "lamp: bulb" ? 1 : 0);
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

}

}  // namespace rtm
