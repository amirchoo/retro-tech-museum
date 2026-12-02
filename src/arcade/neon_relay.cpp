#include "arcade/neon_relay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <imgui.h>
#include <imgui_impl_opengl3.h>

namespace rtm {
namespace {
constexpr float kJumpSeconds = 0.65f;
constexpr ImU32 kCyan = IM_COL32(89, 235, 225, 255);
constexpr ImU32 kPink = IM_COL32(243, 94, 146, 255);
constexpr ImU32 kGold = IM_COL32(255, 212, 100, 255);
}  // namespace

unsigned NeonRelay::random(unsigned count) {
    randomState_ ^= randomState_ << 13;
    randomState_ ^= randomState_ >> 17;
    randomState_ ^= randomState_ << 5;
    return randomState_ % count;
}

void NeonRelay::nextRow() {
    tiles_.fill(TrackTile::Clear);
    if (distance_ > 4 && distance_ % 7 == 4) {
        tiles_.fill(TrackTile::Hurdle);
        return;
    }
    const unsigned spark = random(lanes);
    tiles_[spark] = TrackTile::Spark;
    const unsigned obstacle = (spark + 1 + random(2)) % lanes;
    tiles_[obstacle] = distance_ % 3 == 1 ? TrackTile::Hurdle : TrackTile::Barrier;
    if (distance_ >= 8 && distance_ % 3 != 0)
        tiles_[3 - spark - obstacle] = distance_ % 2 == 0 ? TrackTile::Hurdle : TrackTile::Barrier;
}

void NeonRelay::open() {
    lane_ = lanes / 2;
    distance_ = score_ = 0;
    progress_ = jumpTime_ = 0.0f;
    tiles_.fill(TrackTile::Clear);
    running_ = crashed_ = false;
}

void NeonRelay::start() {
    open();
    tiles_ = {TrackTile::Barrier, TrackTile::Spark, TrackTile::Clear};
    running_ = true;
}

void NeonRelay::move(int direction) {
    if (running_) lane_ = std::clamp(lane_ + direction, 0, lanes - 1);
}

void NeonRelay::jump() {
    if (running_ && jumpTime_ == 0.0f) jumpTime_ = kJumpSeconds;
}

float NeonRelay::jumpHeight() const {
    const float t = jumpTime_ / kJumpSeconds;
    return 4.0f * t * (1.0f - t);
}

void NeonRelay::update(float seconds) {
    while (running_ && seconds > 0.0f) {
        const float duration = std::max(0.63f, 1.65f - distance_ * 0.023f);
        const float untilRow = (1.0f - progress_) * duration;
        const float step = std::min(seconds, untilRow);
        jumpTime_ = std::max(0.0f, jumpTime_ - step);
        if (seconds < untilRow) {
            progress_ += step / duration;
            return;
        }
        seconds -= step;
        const auto tile = tiles_[lane_];
        if (tile == TrackTile::Barrier || (tile == TrackTile::Hurdle && jumpHeight() < 0.35f)) {
            running_ = false;
            crashed_ = true;
            progress_ = 1.0f;
            return;
        }
        ++distance_;
        score_ += 10;
        if (tile == TrackTile::Spark) score_ += 40;
        if (tile == TrackTile::Hurdle) score_ += 20;
        if (tile == TrackTile::Clear &&
            ((lane_ > 0 && tiles_[lane_ - 1] == TrackTile::Barrier) ||
             (lane_ + 1 < lanes && tiles_[lane_ + 1] == TrackTile::Barrier))) score_ += 15;
        best_ = std::max(best_, score_);
        progress_ = 0.0f;
        nextRow();
    }
}

ImVec2 projectArcadePoint(const glm::mat4& localToClip, glm::vec3 point) {
    const auto& size = ImGui::GetIO().DisplaySize;
    const glm::vec4 clip = localToClip * glm::vec4(point, 1.0f);
    return ImVec2((0.5f + 0.5f * clip.x / clip.w) * size.x,
                  (0.5f - 0.5f * clip.y / clip.w) * size.y);
}

ArcadeDisplay::~ArcadeDisplay() {
    glDeleteFramebuffers(1, &framebuffer_);
    glDeleteTextures(1, &texture_);
}

GLuint ArcadeDisplay::render(const NeonRelay& game) {
    constexpr int width = 480, height = 520;
    GLint previousFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
    if (!framebuffer_) {
        glGenFramebuffers(1, &framebuffer_);
        glGenTextures(1, &texture_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
            glDeleteFramebuffers(1, &framebuffer_);
            glDeleteTextures(1, &texture_);
            framebuffer_ = texture_ = 0;
            return 0;
        }
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    }

    ImDrawList canvas(ImGui::GetDrawListSharedData());
    canvas._ResetForNewFrame();
    const ImVec2 origin(0, 0), end(width, height);
    canvas.PushClipRect(origin, end, false);
    canvas.PushTexture(ImGui::GetIO().Fonts->TexRef);
    auto* draw = &canvas;
    auto* font = ImGui::GetFont();
    draw->AddRectFilledMultiColor(origin, end, IM_COL32(35, 17, 67, 255), IM_COL32(35, 17, 67, 255),
                                  IM_COL32(12, 12, 35, 255), IM_COL32(12, 12, 35, 255));
    const float center = origin.x + width * 0.5f;
    const float skyline = origin.y + height * 0.28f;
    const float finish = end.y - height * 0.13f;
    const auto track = [&](float lane, float depth) {
        const float half = width * (0.10f + 0.34f * depth);
        return ImVec2(center + half * lane, skyline + (finish - skyline) * depth);
    };
    draw->AddCircleFilled(ImVec2(center, skyline), height * 0.14f, IM_COL32(247, 118, 124, 255));
    draw->AddQuadFilled(track(-1.0f, 0.0f), track(1.0f, 0.0f), track(1.0f, 1.0f), track(-1.0f, 1.0f),
                        IM_COL32(24, 20, 55, 255));
    for (int i = 0; i <= NeonRelay::lanes; ++i) {
        const float lane = -1.0f + 2.0f * i / NeonRelay::lanes;
        draw->AddLine(track(lane, 0.0f), track(lane, 1.0f), i % 3 == 0 ? kCyan : IM_COL32(86, 62, 133, 255));
    }
    for (int i = 0; i < 9; ++i) {
        const float t = std::fmod((i + game.progress()) / 9.0f, 1.0f);
        draw->AddLine(track(-1.0f, t * t), track(1.0f, t * t), IM_COL32(74, 53, 114, 255));
    }

    if (game.running() || game.crashed()) {
        const float depth = game.progress() * game.progress();
        for (int i = 0; i < NeonRelay::lanes; ++i) {
            const auto tile = game.tiles()[i];
            const auto point = track((i - 1.0f) * (2.0f / 3.0f), depth);
            const float half = width * (0.012f + 0.046f * depth);
            if (tile == TrackTile::Spark) {
                draw->AddQuadFilled(ImVec2(point.x, point.y - half * 2), ImVec2(point.x + half, point.y - half),
                    point, ImVec2(point.x - half, point.y - half), kGold);
            } else if (tile != TrackTile::Clear) {
                const bool tall = tile == TrackTile::Barrier;
                const ImVec2 lo(point.x - half, point.y - half * (tall ? 2.0f : 0.55f));
                const ImVec2 hi(point.x + half, point.y);
                const ImU32 color = tall ? kPink : kGold;
                draw->AddRectFilled(lo, hi, IM_COL32(54, 28, 76, 255), 2.0f);
                draw->AddRect(lo, hi, color, 2.0f, 0, 2.0f);
            }
        }
        const auto feet = track((game.lane() - 1.0f) * (2.0f / 3.0f), 1.0f);
        const float radius = std::min(width * 0.031f, height * 0.045f);
        const float y = feet.y - game.jumpHeight() * height * 0.25f;
        draw->AddTriangleFilled(ImVec2(feet.x, y - radius * 2.0f), ImVec2(feet.x + radius, y),
                                ImVec2(feet.x - radius, y), game.crashed() ? kPink : kCyan);

    }
    if (!game.running()) {
        const char* heading = game.crashed() ? "RUN OVER" : "READY TO RUN";
        const auto span = font->CalcTextSizeA(31.0f, width, 0.0f, heading);
        const float y = origin.y + height * 0.45f;
        draw->AddRectFilled(ImVec2(center - span.x * 0.5f - 15, y - 8),
                           ImVec2(center + span.x * 0.5f + 15, y + span.y + 8), IM_COL32(20, 16, 45, 240), 4.0f);
        draw->AddText(font, 31.0f, ImVec2(center - span.x * 0.5f, y), kGold, heading);
    }
    draw->AddText(font, 27.0f, ImVec2(33, 29), kCyan, "NEON RELAY");
    char score[64];
    std::snprintf(score, sizeof(score), "SCORE %05d   BEST %05d", game.score(), game.best());
    draw->AddText(font, 23.0f, ImVec2(33, 64), kGold, score);
    draw->AddText(font, 19.0f, ImVec2(38, height - 54.0f),
                  IM_COL32(224, 207, 245, 255), "CABINET BUTTONS  /  ESC TO LEAVE");

    ImDrawData drawData;
    drawData.Valid = true;
    drawData.DisplayPos = origin;
    drawData.DisplaySize = end;
    drawData.FramebufferScale = ImVec2(1, 1);
    drawData.Textures = &ImGui::GetPlatformIO().Textures;
    drawData.AddDrawList(&canvas);
    ImGui_ImplOpenGL3_RenderDrawData(&drawData);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
    return texture_;
}
void drawCabinetControls(NeonRelay& game, const glm::mat4& localToClip) {
    struct Control {
        glm::vec3 anchor;
        const char* label;
        int direction;
    };
    // Positions on the bundled OBJ's control deck, in its model coordinates.
    const std::array<Control, 3> controls{{
        {{ 0.1527f, 0.9330f, -0.5934f}, "LEFT",  -1},
        {{-0.1559f, 0.9330f, -0.5934f}, "JUMP",   0},
        {{-0.2655f, 0.9330f, -0.5934f}, "RIGHT",  1},
    }};
    const auto& io = ImGui::GetIO();
    auto* draw = ImGui::GetForegroundDrawList();
    const float radius = std::clamp(io.DisplaySize.y * 0.023f, 7.0f, 17.0f);
    const float labelStep = std::max(radius * 3.6f, 41.0f);
    int nearest = -1;
    float nearestDistance = radius * radius * 1.45f;
    for (int i = 0; i < static_cast<int>(controls.size()); ++i) {
        const auto& control = controls[i];
        if (!game.running() && control.direction != 0) continue;
        const ImVec2 point = projectArcadePoint(localToClip, control.anchor);
        const float dx = io.MousePos.x - point.x, dy = io.MousePos.y - point.y;
        const float distance = dx * dx + dy * dy;
        const bool hover = distance < radius * radius * 1.45f;
        if (distance < nearestDistance) {
            nearestDistance = distance;
            nearest = i;
        }

        const char* label = game.running() ? control.label : game.crashed() ? "RETRY" : "START";
        const ImU32 color = control.direction == 0 ? kGold : kCyan;
        const auto text = ImGui::CalcTextSize(label);
        const ImVec2 labelCenter(io.DisplaySize.x * 0.50f + labelStep * 1.8f * control.direction,
                                 std::min(point.y + 45.0f, io.DisplaySize.y - 24.0f));
        const ImVec2 labelStart(labelCenter.x - text.x * 0.5f, labelCenter.y);
        const ImVec2 boxMin(labelStart.x - 5.0f, labelStart.y - 3.0f);
        const ImVec2 boxMax(labelStart.x + text.x + 5.0f, labelStart.y + text.y + 3.0f);
        draw->AddLine(point, ImVec2(labelCenter.x, boxMin.y), color, 1.0f);
        if (hover) draw->AddCircleFilled(point, radius, IM_COL32(53, 57, 68, 155));
        draw->AddCircle(point, radius, color, 0, hover ? 2.6f : 1.5f);
        draw->AddRectFilled(boxMin, boxMax, IM_COL32(16, 15, 31, 240), 3.0f);
        draw->AddText(labelStart, color, label);
    }

    if (nearest >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const int direction = controls[nearest].direction;
        if (!game.running()) game.start();
        else if (direction == 0) game.jump();
        else game.move(direction);
    }
}

}  // namespace rtm
