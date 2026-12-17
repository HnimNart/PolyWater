#pragma once

#include <filesystem>

#include "scene_definition.hpp"

namespace core
{
class CameraManipulator;
}

namespace scene
{

class SceneResourcesManager;

class SceneSaver
{
public:
  [[nodiscard]] bool save(const std::filesystem::path& filepath,
                          const SceneDefinition& data) const;
  [[nodiscard]] bool save(const std::filesystem::path& filepath,
                          const SceneDefinition& source,
                          const SceneResourcesManager& resources,
                          const core::CameraManipulator& camera) const;
};

}  // namespace scene
