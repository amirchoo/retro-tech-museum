// Retro Tech Museum -- entry point.
//
// Controls:  click the view to capture the mouse, Tab/Esc to release it
//            WASD move, Shift sprint, F fly mode (Space/Ctrl up/down)
//            T toggle raster / path tracing, L flashlight, F5 reload shaders
//
// Flags:     --smoke-test <out.png>   render a few frames, save a screenshot, exit (0 = OK)
//            --mode raster|cast|trace|split   start in this render mode
//            --view shaded|normals|instances   (cast mode debug view)
//            --frames N --spp N --bounces N --scale X --indirect-clamp X --test-scene --no-ui

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <stb_image_write.h>

#include "arcade/neon_relay.h"
#include "core/camera.h"
#include "core/gl.h"
#include "core/mesh_gpu.h"
#include "core/shader.h"
#include "core/window.h"
#include "raster/raster_renderer.h"
#include "scene/gpu_scene.h"
#include "scene/scene.h"
#include "scene/gallery.h"
#include "scene/exhibit_interaction.h"
#include "geometry/qem.h"
#include "scene/lights.h"
#include "tracer/base_color_textures.h"
#include "tracer/path_tracer.h"
#include "tracer/test_scene.h"

#ifdef _WIN32
// Laptops with Intel + NVIDIA/AMD otherwise start us on the slow integrated GPU.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace {

enum class RenderMode { Raster = 0, PathTrace = 1, Split = 2, Cast = 3 };

struct InspectionBackdrop {
    GLuint framebuffer = 0, texture = 0, depth = 0;
    int sourceWidth = 0, sourceHeight = 0;
    bool ready = false;

    ~InspectionBackdrop() {
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteTextures(1, &texture);
        glDeleteRenderbuffers(1, &depth);
    }

    bool begin(int width, int height) {
        if (!framebuffer) {
            glGenFramebuffers(1, &framebuffer);
            glGenTextures(1, &texture);
            glGenRenderbuffers(1, &depth);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        const int w = std::max(1, width / 4);
        const int h = std::max(1, height / 4);
        if (sourceWidth != width || sourceHeight != height) {
            sourceWidth = width;
            sourceHeight = height;
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            glBindRenderbuffer(GL_RENDERBUFFER, depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
        }
        glViewport(0, 0, w, h);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
};

bool saveScreenshot(const char* path, int w, int h) {
    if (w <= 0 || h <= 0) return false;
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    stbi_flip_vertically_on_write(1);
    const bool saved = stbi_write_png(path, w, h, 3, px.data(), w * 3) != 0;
    double luminanceSum = 0.0;
    for (size_t i = 0; i < px.size(); i += 3)
        luminanceSum += 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2];
    const double meanLuminance = luminanceSum / (255.0 * w * h);
    std::printf("[smoke-test] mean luminance %.5f\n", meanLuminance);
    return saved && meanLuminance >= 0.01;
}

void clampToGallery(glm::vec3& p, float radius) {
    p.x = std::clamp(p.x, -rtm::kHallHalfWidth + radius, rtm::kHallHalfWidth - radius);
    p.y = std::clamp(p.y, radius, rtm::kHallHeight - radius);
    p.z = std::clamp(p.z, -rtm::kHallHalfLength + radius, rtm::kHallHalfLength - radius);
}

void resolveCameraCollision(const rtm::Scene& scene, glm::vec3& position, bool fly) {
    constexpr float kRadius = 0.22f;
    constexpr float kEyeHeight = 1.6f;
    constexpr float kBodyHeight = 1.8f;
    constexpr float kSkin = 0.001f;

    clampToGallery(position, kRadius);

    const float bodyMinY = fly ? position.y - kRadius : position.y - kEyeHeight;
    const float bodyMaxY = fly ? position.y + kRadius : bodyMinY + kBodyHeight;
    for (int pass = 0; pass < 2; ++pass) {
        for (const rtm::Instance& instance : scene.instances) {
            if (instance.name == "hallway") continue;
            const rtm::Mesh& mesh = scene.meshes[static_cast<size_t>(instance.mesh)];
            const rtm::AABB bounds = mesh.bounds.transformed(instance.transform.matrix());
            if (!bounds.valid() || bodyMaxY <= bounds.min.y || bodyMinY >= bounds.max.y) continue;

            const glm::vec2 minXZ(bounds.min.x - kRadius, bounds.min.z - kRadius);
            const glm::vec2 maxXZ(bounds.max.x + kRadius, bounds.max.z + kRadius);
            if (position.x < minXZ.x || position.x > maxXZ.x || position.z < minXZ.y || position.z > maxXZ.y)
                continue;

            const float pushLeft = position.x - minXZ.x;
            const float pushRight = maxXZ.x - position.x;
            const float pushBack = position.z - minXZ.y;
            const float pushForward = maxXZ.y - position.z;
            const float pushX = std::min(pushLeft, pushRight);
            const float pushZ = std::min(pushBack, pushForward);
            if (pushX < pushZ)
                position.x += pushLeft < pushRight ? -(pushLeft + kSkin) : (pushRight + kSkin);
            else
                position.z += pushBack < pushForward ? -(pushBack + kSkin) : (pushForward + kSkin);
            clampToGallery(position, kRadius);
        }
    }
}

void drawRaster(const rtm::Scene& scene, const std::vector<rtm::GpuMesh>& meshes, const rtm::Shader& sh) {
    for (const rtm::Instance& inst : scene.instances) {
        const glm::mat4 model = inst.transform.matrix();
        sh.set("uModel", model);
        sh.set("uNormalMatrix", glm::mat3(glm::transpose(glm::inverse(model))));
        const rtm::Mesh& mesh = scene.meshes[static_cast<size_t>(inst.mesh)];
        for (const rtm::SubMesh& sm : mesh.submeshes) {
            const rtm::Material& m = scene.materials[static_cast<size_t>(sm.material)];
            sh.set("uBaseColor", m.baseColor);
            sh.set("uMetallic", m.metallic);
            sh.set("uRoughness", m.roughness);
            sh.set("uEmission", m.emission);
            meshes[static_cast<size_t>(inst.mesh)].drawSubMesh(sm);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    const char* smokeOut = nullptr;
    RenderMode mode = RenderMode::Raster;
    int castView = 0;
    int smokeFrames = 30;
    bool testScene = false, noUi = false;
    rtm::TracerSettings initialSettings;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-test") == 0 && i + 1 < argc) smokeOut = argv[++i];
        else if (std::strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            const char* value = argv[++i];
            mode = std::strcmp(value, "cast") == 0 ? RenderMode::Cast :
                   std::strcmp(value, "trace") == 0 ? RenderMode::PathTrace :
                   std::strcmp(value, "split") == 0 ? RenderMode::Split : RenderMode::Raster;
        }
        else if (std::strcmp(argv[i], "--view") == 0 && i + 1 < argc) {
            const char* v = argv[++i];
            castView = std::strcmp(v, "normals") == 0 ? 1 : std::strcmp(v, "instances") == 0 ? 2 : 0;
        }
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) smokeFrames = std::max(1, std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--spp") == 0 && i + 1 < argc) initialSettings.samplesPerFrame = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--bounces") == 0 && i + 1 < argc) initialSettings.maxBounces = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) initialSettings.resolutionScale = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--indirect-clamp") == 0 && i + 1 < argc) initialSettings.indirectClamp = static_cast<float>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--test-scene") == 0) testScene = true;
        else if (std::strcmp(argv[i], "--no-ui") == 0) noUi = true;
    }

    rtm::Window window(1280, 720, "Retro Tech Museum");
    if (!window.ok()) return 1;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;  // don't litter imgui.ini into the repo
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window.handle(), true);
    ImGui_ImplOpenGL3_Init(rtm::kGLSLVersion);

    rtm::Shader rasterShader("raster_basic.vert", "raster_basic.frag");
    rtm::RasterRenderer rasterRenderer;
    rtm::Shader castShader("fullscreen.vert", "debug_cast.frag");
    rtm::TracerBaseColorTextures traceTextures;
    rtm::PathTracer tracer;
    tracer.setSettings(initialSettings);
    rtm::TracerSettings traceSettings = tracer.settings();
    if (!rasterShader.ok() || !rasterRenderer.ok() || !castShader.ok() || !tracer.ok()) return 1;

    rtm::Scene scene = testScene ? rtm::makeTracerTestScene() : rtm::makeGallery();
    std::vector<rtm::GpuMesh> gpuMeshes;
    gpuMeshes.reserve(scene.meshes.size());
    for (const rtm::Mesh& m : scene.meshes) gpuMeshes.emplace_back(m);
    rtm::GpuScene gpuScene;
    rtm::GpuScene inspectionGpuScene;
    rtm::Scene traceScene;
    int bulbMaterial = -1;
    int arcadeMaterial = -1;
    const auto loadTraceTextures = [&] {
        traceTextures.load(scene);
        tracer.setBaseColorTextures(traceTextures.texture(), traceTextures.layerCount(), traceTextures.firstMaskedLayer());
        tracer.setNormalTextures(traceTextures.normalTexture(), traceTextures.normalLayerCount());
        const auto bulb = std::find_if(scene.materials.begin(), scene.materials.end(),
            [](const rtm::Material& material) { return material.name == "lamp: bulb"; });
        bulbMaterial = bulb == scene.materials.end() ? -1 : static_cast<int>(bulb - scene.materials.begin());
        arcadeMaterial = -1;
        for (const auto& instance : scene.instances) {
            if (!instance.exhibit || instance.name != "Arcade cabinet") continue;
            const auto& mesh = scene.meshes[instance.mesh];
            if (!mesh.submeshes.empty() && mesh.name.rfind("placeholder: ", 0) != 0)
                arcadeMaterial = mesh.submeshes.front().material;
            break;
        }
    };
    float traceMeshRatio = 0.25f;
    auto rebuildTraceScene = [&] {
        traceScene = scene;
        rtm::openTraceLampRims(traceScene);
        if (!testScene && traceMeshRatio < 1.0f) {
            for (const auto& instance : scene.instances) {
                if (!instance.exhibit) continue;
                const auto& mesh = scene.meshes[instance.mesh];
                // Simplification can distort screen reflections and hide the clock dial.
                const bool needsOriginalMesh = instance.name == "Arcade cabinet" || instance.name == "CRT television" ||
                                               instance.name == "Telephone wall clock";
                if (needsOriginalMesh || mesh.name.rfind("placeholder: ", 0) == 0) continue;
                traceScene.meshes[instance.mesh] = rtm::decimate(mesh, traceMeshRatio);
            }
        }
        traceTextures.remapMaterials(traceScene);
        gpuScene.upload(traceScene);
    };
    loadTraceTextures();
    rebuildTraceScene();

    GLuint emptyVao = 0;  // core profile needs a bound VAO even for attribute-less draws
    glGenVertexArrays(1, &emptyVao);

    rtm::Camera camera;
    camera.position = {0.0f, 1.6f, 6.0f};  // hallway entrance, looking down the hall (-Z)
    rtm::SpotLight light;  // material test scene and debug ray caster
    float lampIntensity = 25.0f;
    bool flashlightOn = true;
    float flashlightIntensity = 6.0f;
    const auto galleryLights = [&] {
        return testScene ? std::vector<rtm::SpotLight>{light} : rtm::galleryLamps(lampIntensity);
    };
    const auto flashlight = [&] {
        rtm::SpotLight f;
        // Held slightly right of and below the eye, pointing where the camera looks.
        f.position = camera.position + 0.15f * camera.right() - glm::vec3(0.0f, 0.15f, 0.0f);
        f.target = f.position + camera.forward();
        f.color = {0.95f, 0.97f, 1.0f};
        f.intensity = flashlightIntensity;
        f.innerDeg = 10.0f;
        f.outerDeg = 20.0f;
        f.radius = 0.0f;
        return f;
    };
    rtm::ExhibitInspection inspection;
    InspectionBackdrop backdrop;
    rtm::Shader backdropShader("fullscreen.vert", "inspect_backdrop.frag");
    bool orbitDragging = false;
    bool playingArcade = false;
    rtm::NeonRelay arcade;
    rtm::ArcadeDisplay arcadeDisplay;
    GLuint arcadeScreen = 0;
    int activeLabel = -1;
    int packedInspection = -1;
    const auto inspectExhibit = [&](int index) {
        const auto& mesh = scene.meshes[scene.instances[index].mesh];
        activeLabel = -1;
        inspection.open(scene, index, !testScene && mesh.name.rfind("placeholder: ", 0) != 0);
        backdrop.ready = false;
        packedInspection = -1;
        window.setCursorCaptured(false);
        tracer.reset();
    };
    float exposure = 1.0f, divider = 0.5f;
    std::vector<float> yawDeg;
    const auto syncExhibitYaw = [&] {
        yawDeg.resize(scene.instances.size());
        for (size_t i = 0; i < scene.instances.size(); ++i) {
            const auto forward = scene.instances[i].transform.rotation * glm::vec3(0, 0, 1);
            yawDeg[i] = glm::degrees(std::atan2(forward.x, forward.z));
        }
    };
    syncExhibitYaw();

    glEnable(GL_DEPTH_TEST);
    GL_CHECK("init");

    bool f5WasDown = false, fWasDown = false, tWasDown = false, lWasDown = false;
    bool draggingDivider = false;
    double lastTime = glfwGetTime();
    int frame = 0;
    bool renderOk = true;
    auto reloadShaders = [&] {
        rasterRenderer.reloadShaders();
        backdropShader.reload();
        backdrop.ready = false;
        castShader.reload();
        tracer.reload();
    };
    while (!window.shouldClose()) {
        glfwPollEvents();
        const double now = glfwGetTime();
        const float dt = static_cast<float>(now - lastTime);
        lastTime = now;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // ---- input ----
        GLFWwindow* h = window.handle();
        ImGuiIO& io = ImGui::GetIO();
        const bool leftClick = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        const bool leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        const bool escapePressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        const bool closeArcade = playingArcade && escapePressed;
        if (closeArcade) {
            playingArcade = false;
            arcade.open();
            arcadeScreen = 0;
            tracer.reset();
        }
        const bool closeInspection = inspection.selected >= 0 && escapePressed && !closeArcade;
        if (closeInspection) inspection.selected = -1;
        const bool closeLabel = activeLabel >= 0 && escapePressed;
        if (closeLabel) activeLabel = -1;

        const bool overDivider = inspection.selected < 0 && activeLabel < 0 && mode == RenderMode::Split && !noUi &&
            std::abs(io.MousePos.x - divider * io.DisplaySize.x) < 12.0f;
        if (!window.cursorCaptured() && !io.WantCaptureMouse && overDivider && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            draggingDivider = true;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || mode != RenderMode::Split) draggingDivider = false;
        if (draggingDivider && io.DisplaySize.x > 0)
            divider = std::clamp(io.MousePos.x / io.DisplaySize.x, 0.0f, 1.0f);
        if (playingArcade || closeArcade) {
            orbitDragging = false;
        } else if (inspection.selected >= 0) {
            if (leftClick) orbitDragging = !io.WantCaptureMouse;
            if (!leftDown) orbitDragging = false;
            if (orbitDragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                inspection.yaw += io.MouseDelta.x * 0.35f;
                inspection.pitch = std::clamp(inspection.pitch + io.MouseDelta.y * 0.35f, -85.0f, 85.0f);
                inspection.autoSpin = false;
            }
            if (!io.WantCaptureMouse && io.MouseWheel != 0.0f) {
                inspection.zoom = std::clamp(inspection.zoom * std::pow(0.85f, io.MouseWheel), 0.60f, 2.5f);
            }
            if (inspection.autoSpin) inspection.yaw = std::remainder(
                inspection.yaw + 35.0f * std::min(dt, 0.1f), 360.0f);
        } else {
            orbitDragging = false;
            const bool captured = window.cursorCaptured();
            if (activeLabel < 0 && !closeLabel && !closeInspection && leftClick && !overDivider && !draggingDivider &&
                (captured || !io.WantCaptureMouse) && io.DisplaySize.x > 0 && io.DisplaySize.y > 0) {
                glm::vec3 direction = camera.forward();
                if (!captured) {
                    const float aspect = io.DisplaySize.x / io.DisplaySize.y;
                    const auto inverse = glm::inverse(camera.projection(aspect) * camera.view());
                    const glm::vec4 point = inverse * glm::vec4(
                        2 * io.MousePos.x / io.DisplaySize.x - 1,
                        1 - 2 * io.MousePos.y / io.DisplaySize.y, -1, 1);
                    direction = glm::normalize(glm::vec3(point) / point.w - camera.position);
                }
                const int picked = rtm::pickSurface(scene, camera.position, direction);
                if (picked >= 0 && scene.instances[picked].exhibit) {
                    inspectExhibit(picked);
                } else if (!noUi && picked >= 0 && scene.instances[picked].exhibitLabel >= 0) {
                    activeLabel = scene.instances[picked].exhibitLabel;
                    window.setCursorCaptured(false);
                } else if (!captured) {
                    window.setCursorCaptured(true);
                }
            }
        }
        if (window.cursorCaptured() &&
            (ImGui::IsKeyPressed(ImGuiKey_Tab, false) || escapePressed))
            window.setCursorCaptured(false);

        auto pressed = [&](int key, bool& wasDown) {
            const bool down = glfwGetKey(h, key) == GLFW_PRESS;
            const bool edge = down && !wasDown && (!io.WantCaptureKeyboard || window.cursorCaptured());
            wasDown = down;
            return edge;
        };
        const RenderMode previousMode = mode;
        if (pressed(GLFW_KEY_F5, f5WasDown)) reloadShaders();
        if (pressed(GLFW_KEY_F, fWasDown) && inspection.selected < 0) camera.fly = !camera.fly;
        if (pressed(GLFW_KEY_L, lWasDown) && inspection.selected < 0) flashlightOn = !flashlightOn;
        if (pressed(GLFW_KEY_T, tWasDown) && inspection.selected < 0)
            mode = mode == RenderMode::Raster ? RenderMode::PathTrace : RenderMode::Raster;

        const glm::vec3 cameraBeforeUpdate = camera.position;
        if (inspection.selected < 0 && activeLabel < 0 && !closeInspection && !closeLabel &&
            (!io.WantCaptureKeyboard || window.cursorCaptured()) && camera.update(h, dt, window.cursorCaptured())) {
            if (!testScene) {
                const glm::vec3 wanted = camera.position;
                camera.position = {cameraBeforeUpdate.x, wanted.y, cameraBeforeUpdate.z};
                camera.position.x = wanted.x;
                resolveCameraCollision(scene, camera.position, camera.fly);
                camera.position.z = wanted.z;
                resolveCameraCollision(scene, camera.position, camera.fly);
            }
            tracer.reset();
        }

        // ---- UI ----
        if (playingArcade) {
            if (glfwGetWindowAttrib(h, GLFW_FOCUSED)) {
                if (arcade.running()) {
                    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) arcade.move(-1);
                    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) arcade.move(1);
                    if (ImGui::IsKeyPressed(ImGuiKey_Space, false) || ImGui::IsKeyPressed(ImGuiKey_UpArrow, false))
                        arcade.jump();
                    arcade.update(std::min(dt, 0.1f));
                } else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
                    arcade.start();
                }
            }
        } else if (!noUi && inspection.selected >= 0) {
            ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
            ImGui::Begin("Inspect exhibit", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            const auto& exhibit = scene.instances[inspection.selected];
            ImGui::TextUnformatted(exhibit.name.c_str());
            if (!testScene && exhibit.name == "Arcade cabinet") {
                if (ImGui::Button("Play Neon Relay")) {
                    inspection.setAngle(0.0f, 14.0f);
                    inspection.zoom = 1.0f;
                    arcade.open();
                    tracer.reset();
                    playingArcade = true;
                }
                ImGui::Separator();
            }
            ImGui::TextDisabled("Drag to orbit | Scroll to zoom");
            if (ImGui::Button("Front")) inspection.setAngle(0.0f, 0.0f);
            ImGui::SameLine();
            if (ImGui::Button("Left")) inspection.setAngle(-90.0f, 0.0f);
            ImGui::SameLine();
            if (ImGui::Button("Right")) inspection.setAngle(90.0f, 0.0f);
            ImGui::SameLine();
            if (ImGui::Button("Back")) inspection.setAngle(180.0f, 0.0f);
            ImGui::SameLine();
            if (ImGui::Button("Top")) inspection.setAngle(0.0f, 89.9f);
            ImGui::Checkbox("Auto-spin", &inspection.autoSpin);
            if (ImGui::Button("Reset view")) inspection.reset();
            ImGui::SameLine();
            if (ImGui::Button("Back to gallery (Esc)")) inspection.selected = -1;
            ImGui::End();
        } else if (!noUi && activeLabel >= 0) {
            const auto& label = rtm::kExhibits[activeLabel];
            ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(21, 18));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.98f, 0.95f, 0.89f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.19f, 0.15f, 0.11f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImVec4(0.36f, 0.28f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4(0.68f, 0.58f, 0.42f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.87f, 0.80f, 0.68f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.93f, 0.84f, 0.67f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.79f, 0.68f, 0.52f, 1.0f));
            ImGui::Begin("Exhibit information", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
            ImGui::TextUnformatted(label.name);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(310.0f, io.DisplaySize.x * 0.75f));
            ImGui::TextDisabled("%s", label.era);
            ImGui::Separator();
            ImGui::TextUnformatted(label.description);
            ImGui::Spacing();
            ImGui::TextUnformatted(label.detail);
            ImGui::PopTextWrapPos();
            ImGui::Separator();
            if (ImGui::Button("Inspect object")) {
                const auto exhibit = std::find_if(scene.instances.begin(), scene.instances.end(),
                    [&](const rtm::Instance& instance) { return instance.exhibit && instance.name == label.name; });
                if (exhibit != scene.instances.end()) inspectExhibit(static_cast<int>(exhibit - scene.instances.begin()));
            }
            ImGui::SameLine();
            if (ImGui::Button("Close (Esc)")) activeLabel = -1;
            ImGui::End();
            ImGui::PopStyleColor(7);
            ImGui::PopStyleVar(2);
        } else if (!noUi) {
            ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSizeConstraints(ImVec2(300, 0), ImVec2(520, std::max(100.0f, io.DisplaySize.y - 20)));
            ImGui::Begin("Museum", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::Text("%.1f fps (%.2f ms)", io.Framerate, 1000.0f / io.Framerate);
            ImGui::Text("GPU: %s", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
            ImGui::Text("Triangles: %zu (%zu instances)", scene.triangleCount(), scene.instances.size());
            ImGui::Text("Camera: %.2f %.2f %.2f", camera.position.x, camera.position.y, camera.position.z);
            ImGui::Separator();
            int modeInt = static_cast<int>(mode);
            ImGui::RadioButton("Raster", &modeInt, 0);
            ImGui::SameLine();
            ImGui::RadioButton("Path trace (T)", &modeInt, 1);
            ImGui::RadioButton("Split comparison", &modeInt, 2);
            ImGui::SameLine();
            ImGui::RadioButton("Debug ray cast", &modeInt, 3);
            mode = static_cast<RenderMode>(modeInt);
            if (mode == RenderMode::Cast) ImGui::Combo("View", &castView, "Shaded + shadows\0Normals\0Instance ID\0");
            ImGui::Checkbox("Fly mode (F)", &camera.fly);
            ImGui::SliderFloat("Move speed", &camera.moveSpeed, 0.5f, 10.0f);
            ImGui::SliderFloat("FOV", &camera.fovY, 30.0f, 100.0f);
            ImGui::SliderFloat("Exposure", &exposure, 0.1f, 4.0f);
            if (mode == RenderMode::PathTrace || mode == RenderMode::Split) {
                ImGui::SliderFloat("Trace resolution", &traceSettings.resolutionScale, 0.25f, 1.0f, "%.2f");
                ImGui::SliderInt("Samples / frame", &traceSettings.samplesPerFrame, 1, 16);
                ImGui::SliderInt("Max bounces", &traceSettings.maxBounces, 1, 16);
                ImGui::SliderFloat("Indirect clamp (0 off)", &traceSettings.indirectClamp, 0.0f, 20.0f, "%.1f");
                ImGui::Text("%u frames / %u spp (%d x %d)", tracer.frames(), tracer.samples(), tracer.width(), tracer.height());
                if (ImGui::Button("Reset accumulation")) tracer.reset();
            }
            if (mode == RenderMode::Split) {
                ImGui::SliderFloat("Divider", &divider, 0.0f, 1.0f, "%.2f");
                ImGui::TextDisabled("Raster left / path trace right");
            }
            if (ImGui::Checkbox("Material test scene", &testScene)) {
                scene = testScene ? rtm::makeTracerTestScene() : rtm::makeGallery();
                gpuMeshes.clear();
                for (const rtm::Mesh& mesh : scene.meshes) gpuMeshes.emplace_back(mesh);
                loadTraceTextures();
                rebuildTraceScene();
                rasterRenderer.invalidateEnvironment();
                syncExhibitYaw();
                camera.position = {0.0f, 1.6f, 6.0f};
                camera.yaw = -90.0f;
                camera.pitch = 0.0f;
                tracer.reset();
            }
            if (!testScene && mode != RenderMode::Raster) {
                ImGui::Text("Tracer triangles: %zu", traceScene.triangleCount());
                ImGui::SliderFloat("Tracer mesh ratio", &traceMeshRatio, 0.05f, 1.0f, "%.2f");
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    rebuildTraceScene();
                    tracer.reset();
                }
            }
            if (ImGui::CollapsingHeader("Exhibits", ImGuiTreeNodeFlags_DefaultOpen)) {
                bool moved = false;
                for (size_t i = 0; i < scene.instances.size(); ++i) {
                    rtm::Instance& inst = scene.instances[i];
                    if (!inst.exhibit) continue;
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::SmallButton("Inspect")) inspectExhibit(static_cast<int>(i));
                    ImGui::PopID();
                    ImGui::SameLine();
                    if (ImGui::SliderFloat(inst.name.c_str(), &yawDeg[i], -180.0f, 180.0f, "%.0f deg")) {
                        const auto& bounds = scene.meshes[inst.mesh].bounds;
                        const glm::vec3 pivot(bounds.center().x, bounds.min.y, bounds.center().z);
                        const glm::vec3 scaledPivot = pivot * inst.transform.scale;
                        const glm::vec3 placedPivot = inst.transform.position + inst.transform.rotation * scaledPivot;
                        inst.transform.rotation = glm::angleAxis(glm::radians(yawDeg[i]), glm::vec3(0, 1, 0));
                        inst.transform.position = placedPivot - inst.transform.rotation * scaledPivot;
                        moved = true;
                    }
                }
                if (moved) {
                    traceScene.instances = scene.instances;
                    gpuScene.updateInstances(traceScene);
                    rasterRenderer.invalidateEnvironment();
                    tracer.reset();
                }
            }
            if (!testScene && ImGui::CollapsingHeader("Lamps", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::SliderFloat("Lamp intensity", &lampIntensity, 0.0f, 80.0f);
                ImGui::Checkbox("Flashlight (L)", &flashlightOn);
                ImGui::SliderFloat("Flashlight intensity", &flashlightIntensity, 0.0f, 30.0f);
            }
            if ((testScene || mode == RenderMode::Cast) && ImGui::CollapsingHeader("Spotlight")) {
                ImGui::DragFloat3("Position", &light.position.x, 0.05f);
                ImGui::DragFloat3("Target", &light.target.x, 0.05f);
                ImGui::ColorEdit3("Color", &light.color.x);
                ImGui::SliderFloat("Intensity", &light.intensity, 0.0f, 150.0f);
                ImGui::SliderFloat("Light radius", &light.radius, 0.0f, 1.0f);
                ImGui::SliderFloat("Inner cone", &light.innerDeg, 1.0f, 60.0f);
                light.outerDeg = std::max(light.outerDeg, light.innerDeg + 0.1f);
                ImGui::SliderFloat("Outer cone", &light.outerDeg, light.innerDeg + 0.1f, 80.0f);
                ImGui::SliderFloat("Ambient", &light.ambient, 0.0f, 0.5f);
            }
            if (ImGui::Button("Reload shaders (F5)")) reloadShaders();
            ImGui::TextDisabled("Click an exhibit to inspect or a paper card to read");
            ImGui::TextDisabled("Click empty space to look | Tab/Esc to release");
            ImGui::End();
        }
        if (mode != previousMode) tracer.reset();

        // ---- render ----
        int fbw, fbh;
        window.framebufferSize(fbw, fbh);
        glViewport(0, 0, fbw, fbh);
        glClearColor(0.05f, 0.05f, 0.06f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        // The playable CRT uses a live raster material. Restore the selected mode on exit.
        const bool split = !playingArcade && mode == RenderMode::Split;
        const bool pathTrace = !playingArcade && (mode == RenderMode::PathTrace || split);
        // The first UI render uploads the font atlas used by the offscreen display.
        if (arcadeMaterial >= 0 && fbw > 0 && fbh > 0 && ImGui::GetFrameCount() > 1 &&
            (playingArcade || !arcadeScreen)) {
            if (!arcadeScreen) tracer.reset();
            arcadeScreen = arcadeDisplay.render(arcade);
        }
        if (pathTrace) {
            traceSettings.transparentBackground = inspection.selected >= 0;
            tracer.setSettings(traceSettings);
        }

        if (fbw > 0 && fbh > 0 && inspection.selected >= 0) {
            const float aspect = static_cast<float>(fbw) / fbh;
            if (backdropShader.ok()) {
                if (!backdrop.ready || backdrop.sourceWidth != fbw || backdrop.sourceHeight != fbh) {
                    backdrop.ready = backdrop.begin(fbw, fbh);
                    if (backdrop.ready) {
                        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                        rasterRenderer.render(scene, gpuMeshes, camera.view(), camera.projection(aspect),
                                              camera.position, galleryLights(), nullptr, exposure,
                                              nullptr, arcadeScreen, arcadeMaterial);
                    }
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                    glViewport(0, 0, fbw, fbh);
                }
                if (backdrop.ready) {
                    glDisable(GL_DEPTH_TEST);
                    backdropShader.use();
                    backdropShader.set("uGallery", 0);
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, backdrop.texture);
                    glBindVertexArray(emptyVao);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                    glBindVertexArray(0);
                    glEnable(GL_DEPTH_TEST);
                }
            }
            const auto& selected = scene.instances[inspection.selected];
            const auto model = selected.transform.matrix();
            const glm::vec3 focus = playingArcade
                ? glm::vec3(model * glm::vec4(0.0f, 1.22f, -0.22f, 1.0f))
                : inspection.center;
            const float cameraDistance = playingArcade ? 0.42f : 1.0f;
            const auto eye = focus + cameraDistance * (inspection.eye(aspect) - inspection.center);
            const glm::vec3 up(0, 1, 0);
            const glm::vec3 right = glm::normalize(glm::cross(focus - eye, up));
            rtm::SpotLight studio;
            studio.target = focus;
            studio.position = eye + inspection.radius * (up + right);
            studio.color = glm::vec3(1.0f);
            studio.intensity = 2.5f * glm::dot(studio.position - studio.target, studio.position - studio.target);
            studio.ambient = 0.35f;
            studio.radius = 0.0f;
            const glm::mat4 view = glm::lookAt(eye, focus, up);
            const glm::mat4 proj = glm::perspective(glm::radians(38.0f), aspect, 0.05f * inspection.radius,
                                                    glm::length(eye - focus) + 3.0f * inspection.radius);
            if (playingArcade) rtm::drawCabinetControls(arcade, proj * view * model);
            if (playingArcade || mode != RenderMode::PathTrace) {
                if (split) {
                    const int leftWidth = static_cast<int>(std::ceil(fbw * divider - 0.5f));
                    glEnable(GL_SCISSOR_TEST);
                    glScissor(0, 0, leftWidth, fbh);
                }
                rasterRenderer.render(scene, gpuMeshes, view, proj, eye, studio, exposure,
                                      &selected, arcadeScreen, arcadeMaterial);
                if (split) glDisable(GL_SCISSOR_TEST);
            }
            if (pathTrace) {
                if (packedInspection != inspection.selected) {
                    rtm::Scene selectedScene;
                    selectedScene.materials = traceScene.materials;
                    selectedScene.meshes.push_back(scene.meshes[selected.mesh]);
                    selectedScene.instances.push_back(selected);
                    selectedScene.instances.front().mesh = 0;
                    inspectionGpuScene.upload(selectedScene);
                    packedInspection = inspection.selected;
                    tracer.reset();
                }
                renderOk = tracer.render(inspectionGpuScene, glm::inverse(proj * view), eye,
                                         {studio}, nullptr, fbw, fbh, -1, arcadeScreen, arcadeMaterial);
                if (!renderOk) break;
                tracer.display(fbw, fbh, exposure, split ? divider : 0.0f);
            }
        } else if (fbw > 0 && fbh > 0) {
            const glm::mat4 view = camera.view();
            const glm::mat4 proj = camera.projection(static_cast<float>(fbw) / static_cast<float>(fbh));
            const auto lights = galleryLights();
            const rtm::SpotLight flashlightLight = flashlight();
            const rtm::SpotLight* extra = flashlightOn && !testScene ? &flashlightLight : nullptr;
            if (mode == RenderMode::Raster || split) {
                rasterRenderer.render(
                    scene,
                    gpuMeshes,
                    view,
                    proj,
                    camera.position,
                    lights,
                    extra,
                    exposure,
                    nullptr,
                    arcadeScreen,
                    arcadeMaterial);
            }
            if (pathTrace) {
                renderOk = tracer.render(gpuScene, glm::inverse(proj * view), camera.position, lights, extra, fbw, fbh,
                                         bulbMaterial, arcadeScreen, arcadeMaterial);
                if (!renderOk) break;
                tracer.display(fbw, fbh, exposure, split ? divider : 0.0f);
            } else if (mode == RenderMode::Cast) {
                castShader.use();
                gpuScene.bind(castShader.id());
                castShader.set("uInvViewProj", glm::inverse(proj * view));
                castShader.set("uCameraPos", camera.position);
                castShader.set("uView", castView);
                castShader.set("uExposure", exposure);
                light.apply(castShader);
                tracer.bindBaseColorTextures(castShader);
                glDisable(GL_DEPTH_TEST);
                glBindVertexArray(emptyVao);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glBindVertexArray(0);
                glEnable(GL_DEPTH_TEST);
            }
        } else tracer.reset();

        if (fbw > 0 && fbh > 0 && split && !noUi && !playingArcade) {
            const float x = divider * io.DisplaySize.x;
            ImGui::GetForegroundDrawList()->AddLine(ImVec2(x, 0), ImVec2(x, io.DisplaySize.y), IM_COL32(255, 255, 255, 200), 2.0f);
        }
        if (!noUi && inspection.selected < 0 && window.cursorCaptured()) {
            const ImVec2 center(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
            auto* overlay = ImGui::GetForegroundDrawList();
            overlay->AddCircleFilled(center, 4.0f, IM_COL32(0, 0, 0, 190));
            overlay->AddCircleFilled(center, 2.0f, IM_COL32(255, 255, 255, 230));
        }
        ImGui::Render();

        if (smokeOut && ++frame == smokeFrames) {
            const bool saved = saveScreenshot(smokeOut, fbw, fbh);
            const bool ok = !rtm::checkGLErrors("smoke test", __FILE__, __LINE__) && saved;
            std::printf("[smoke-test] %s -> %s (%u spp, %d x %d)\n", ok ? "OK" : "FAILED", smokeOut,
                        tracer.samples(), tracer.width(), tracer.height());
            glDeleteVertexArrays(1, &emptyVao);
            ImGui_ImplOpenGL3_Shutdown();
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
            return ok ? 0 : 1;
        }
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        GL_CHECK("frame");
        window.swap();
    }

    glDeleteVertexArrays(1, &emptyVao);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    return renderOk ? 0 : 1;
}
