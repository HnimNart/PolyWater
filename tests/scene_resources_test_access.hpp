#pragma once

#include "scene/resources/scene_resources.hpp"

namespace scene
{

// Lets tests build scenes, or state that only a load or bake can make, without
// files. Edits go through the methods of SceneResourcesManager.
struct SceneResourcesTestAccess
{
  /**********************************************************/
  static Scene& data(SceneResourcesManager& resources)
  /**********************************************************/
  {
    return resources.m_scene_resources;
  }
};

}  // namespace scene
