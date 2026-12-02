#pragma once

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

#include "core/gl.h"

namespace rtm {

enum class TrackTile { Clear, Spark, Hurdle, Barrier };

class NeonRelay {
public:
    static constexpr int lanes = 3;

    void open();
    void start();
    void move(int direction);
    void jump();
    void update(float seconds);

    int lane() const { return lane_; }
    int distance() const { return distance_; }
    int score() const { return score_; }
    int best() const { return best_; }
    float progress() const { return progress_; }
    float jumpHeight() const;
    const std::array<TrackTile, lanes>& tiles() const { return tiles_; }
    bool running() const { return running_; }
    bool crashed() const { return crashed_; }

private:
    void nextRow();
    unsigned random(unsigned count);

    std::array<TrackTile, lanes> tiles_{};
    uint32_t randomState_ = 0x8cad452bu;
    int lane_ = lanes / 2;
    int distance_ = 0, score_ = 0, best_ = 0;
    float progress_ = 0.0f, jumpTime_ = 0.0f;
    bool running_ = false, crashed_ = false;
};

class ArcadeDisplay {
public:
    ArcadeDisplay() = default;
    ~ArcadeDisplay();
    ArcadeDisplay(const ArcadeDisplay&) = delete;
    ArcadeDisplay& operator=(const ArcadeDisplay&) = delete;

    GLuint render(const NeonRelay& game);

private:
    GLuint framebuffer_ = 0;
    GLuint texture_ = 0;
};
void drawCabinetControls(NeonRelay& game, const glm::mat4& localToClip);

}  // namespace rtm
