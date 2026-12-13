#pragma once

#include <filesystem>

#include "scene_data.hpp"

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
                          const SceneData& data) const;
  [[nodiscard]] bool save(const std::filesystem::path& filepath,
                          const SceneData& source,
                          const SceneResourcesManager& resources,
                          const core::CameraManipulator& camera) const;
};

}  // namespace scene
