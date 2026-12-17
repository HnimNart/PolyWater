#pragma once

#include <string>

namespace scene
{
class SceneResourcesManager;

std::string lightmapFingerprint(const SceneResourcesManager& resources);
std::string lightmapUvFingerprint(const SceneResourcesManager& resources);
}
