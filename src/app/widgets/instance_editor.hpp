#pragma once

#include <map>

#include "renderer/shader_manager.hpp"
#include "scene/resources/scene_resources.hpp"

namespace app
{

class InstanceEditor
{
public:
  bool render(scene::SceneResourcesManager&                            resources,
              const std::map<MaterialType, MaterialEntry>& shaderRegistry);

private:
  char m_search[128] = {};
};

}  // namespace app
