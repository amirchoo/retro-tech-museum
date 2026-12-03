#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

#include "scene/scene.h"

namespace rtm {

// Pick the closest visible surface, including architecture that can block an interaction.
inline int pickSurface(const Scene& scene, glm::vec3 origin, glm::vec3 direction) {
    int selected = -1;
    float nearest = std::numeric_limits<float>::infinity();
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const auto& instance = scene.instances[i];
        const auto& mesh = scene.meshes[instance.mesh];
        const auto bounds = mesh.bounds.transformed(instance.transform.matrix());
        // Broad phase uses a conservative bounding sphere.
        const auto offset = bounds.center() - origin;
        const float along = glm::dot(offset, direction);
        const auto perpendicular = offset - along * direction;
        const auto extent = bounds.extent();
        if (glm::dot(perpendicular, perpendicular) > 0.25f * glm::dot(extent, extent)) continue;

        const auto inverse = glm::inverse(instance.transform.matrix());
        const glm::vec3 o = inverse * glm::vec4(origin, 1.0f);
        const glm::vec3 d = inverse * glm::vec4(direction, 0.0f);
        for (size_t j = 0; j + 2 < mesh.indices.size(); j += 3) {
            const auto a = mesh.vertices[mesh.indices[j]].position;
            const auto ab = mesh.vertices[mesh.indices[j + 1]].position - a;
            const auto ac = mesh.vertices[mesh.indices[j + 2]].position - a;
            const auto p = glm::cross(d, ac);
            const float det = glm::dot(ab, p);
            if (std::abs(det) < 1e-12f) continue;
            const auto delta = o - a;
            const float u = glm::dot(delta, p) / det;
            if (u < 0.0f || u > 1.0f) continue;
            const auto q = glm::cross(delta, ab);
            const float v = glm::dot(d, q) / det;
            const float t = glm::dot(ac, q) / det;
            if (v >= 0.0f && u + v <= 1.0f && t > 0.001f && t < nearest) {
                nearest = t;
                selected = static_cast<int>(i);
            }
        }
    }
    return selected;
}

inline int pickExhibit(const Scene& scene, glm::vec3 origin, glm::vec3 direction) {
    const int hit = pickSurface(scene, origin, direction);
    return hit >= 0 && scene.instances[hit].exhibit ? hit : -1;
}

struct ExhibitInspection {
    int selected = -1;
    glm::vec3 center{0.0f};
    float radius = 1.0f;
    float frontYaw = 0.0f;
    float yaw = 0.0f;
    float pitch = 18.0f;
    float zoom = 1.0f;
    bool autoSpin = false;

    void setAngle(float degreesFromFront, float elevation) {
        yaw = frontYaw + degreesFromFront;
        pitch = elevation;
        autoSpin = false;
    }

    void reset() {
        setAngle(25.0f, 18.0f);
        zoom = 1.0f;
    }

    void open(const Scene& scene, int index, bool modelFacesNegativeZ) {
        selected = index;
        const auto& instance = scene.instances[index];
        const auto& bounds = scene.meshes[instance.mesh].bounds;
        center = glm::vec3(instance.transform.matrix() * glm::vec4(bounds.center(), 1.0f));
        radius = std::max(0.005f, 0.5f * glm::length(bounds.extent() * instance.transform.scale));
        const auto front = instance.transform.rotation * glm::vec3(0, 0, modelFacesNegativeZ ? -1 : 1);
        frontYaw = glm::degrees(std::atan2(front.x, front.z));
        reset();
    }

    void openCard(const Scene& scene, int index) {
        selected = index;
        const auto& instance = scene.instances[index];
        const auto& mesh = scene.meshes[instance.mesh];
        const auto& paper = mesh.submeshes.back();
        const auto model = instance.transform.matrix();
        AABB bounds;
        for (uint32_t i = 0; i < paper.indexCount; ++i) {
            const auto& vertex = mesh.vertices[mesh.indices[paper.firstIndex + i]];
            bounds.grow(glm::vec3(model * glm::vec4(vertex.position, 1.0f)));
        }
        center = bounds.center();
        radius = std::max(0.005f, 0.5f * glm::length(bounds.extent()));
        const auto normal = instance.transform.rotation * mesh.vertices[mesh.indices[paper.firstIndex]].normal;
        frontYaw = glm::degrees(std::atan2(normal.x, normal.z));
        setAngle(0.0f, glm::degrees(std::atan2(normal.y, glm::length(glm::vec2(normal.x, normal.z)))));
        zoom = 0.83f;
    }

    glm::vec3 eye(float aspect) const {
        const float y = glm::radians(yaw);
        const float p = glm::radians(pitch);
        const float vertical = glm::radians(19.0f);
        const float halfAngle = std::min(vertical, std::atan(std::tan(vertical) * aspect));
        const float distance = radius * 1.10f * zoom / std::sin(halfAngle);
        return center + distance * glm::vec3(std::sin(y) * std::cos(p), std::sin(p), std::cos(y) * std::cos(p));
    }
};

}  // namespace rtm
