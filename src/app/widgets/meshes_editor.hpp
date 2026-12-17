#pragma once

#include "scene/resources/scene_resources.hpp"

namespace app
{

class MeshEditor
{
public:
  bool render(scene::SceneResourcesManager& resources);

private:
  char m_search[128] = {};
};

}  // namespace app
