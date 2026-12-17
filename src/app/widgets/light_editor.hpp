#pragma once

#include <memory>

#include "scene/resources/scene_resources.hpp"
#include "sky.hpp"

class IDeviceAssets;

namespace app
{

class LightEditor
{
public:
  scene::LightChangedBitMask render(scene::SceneResourcesManager&             resources,
                             const std::shared_ptr<IDeviceAssets>& deviceResources);

  bool showGizmos() const { return m_showGizmos; }

private:
  SkyEditor m_skyEditor;
  bool m_showGizmos = true;
};

}  // namespace app
