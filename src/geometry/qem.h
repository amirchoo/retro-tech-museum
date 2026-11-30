#pragma once

#include "scene/scene.h"

namespace rtm {

// Preserve seams and topology. Constraints can keep the result above the requested ratio.
Mesh decimate(const Mesh& mesh, float targetRatio);

}  // namespace rtm
