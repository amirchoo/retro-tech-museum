#pragma once
// The exhibition hallway: architecture + one slot per exhibit.
//
//                 far wall (z = -7)
//          ┌──────────────────────────┐
//          │         [arcade]         │  z = -6.2  floor-standing, faces the entrance
//          │                          │
//   left   │ [CRT TV]       [radio]   │  z = -3    pedestals at x = ±1.5,
//   wall   │ [clock]        [boombox] │  z =  0    exhibits face the walkway
//   x=-2.2 │ [camera]   [typewriter]  │  z = +3
//          │                          │
//          │           you            │  camera starts at z = +6, looking -Z
//          └──────────────────────────┘
//                 entrance (z = +7)
//
// Each slot loads its OBJ, with a box fallback for missing or unreadable assets.
#include <array>

#include <vector>

#include "scene/lights.h"
#include "scene/scene.h"

namespace rtm {

struct ExhibitSlot {
    const char* name;
    const char* objPath;       // relative to assets/ -- where the converted model must go
    glm::vec3 size;            // approximate real size in metres (w, h, d); placeholder + fit target
    glm::vec3 position;        // world position of the object's bottom centre
    float yawDeg;              // which way its front (+Z) faces
    bool onPedestal;
    const char* era;
    const char* description;
    const char* detail;
};

constexpr float kPedestalHeight = 1.0f;
constexpr float kPedestalSize = 0.6f;
constexpr float kHallHalfWidth = 2.2f;
constexpr float kHallHalfLength = 7.0f;
constexpr float kHallHeight = 3.5f;

// Order = exhibit index used everywhere (ImGui, report). Edit positions here only.
extern const std::array<ExhibitSlot, 7> kExhibits;

Scene makeGallery();

// One hanging lamp above each exhibit (raster lights). The matching lamp meshes are part of
// makeGallery(); the spotlight sits at the bulb hidden inside each rusty shade and points at
// the exhibit. The path tracer does not use these yet (see docs/TRACER_TODO.md).
constexpr float kLampDrop = 0.80f;  // ceiling -> bulb distance
std::vector<SpotLight> galleryLamps(float intensity = 25.0f);

// Uniform scale + translation that drops a mesh with object-space `bounds` into `slot`:
// largest dimension fitted to the slot, bottom centre on the slot position.
Transform fitToSlot(const AABB& bounds, const ExhibitSlot& slot);

}  // namespace rtm
