#pragma once

#include <iosfwd>

#include "scene/scene.h"

namespace rtm {

// Loads one asset-relative OBJ. Returns -1 and leaves the scene intact on parse failure.
int loadObj(Scene& scene, const std::string& assetRelativePath);

// Also supports in-memory geometry. Libraries are resolved relative to assetRelativePath.
int loadObj(Scene& scene, std::istream& input, const std::string& assetRelativePath);

}  // namespace rtm
