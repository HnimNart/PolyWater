#pragma once

#include <functional>
#include <memory>
#include <string>

#include "asset_widgets.hpp"
#include "core/image.hpp"
#include "renderer/interfaces/device_assets_interface.hpp"
#include "scene/resources/scene_resources.hpp"

namespace app
{

class TextureEditor
{
public:
  // addFile is called to let the user choose an image to load.
  void render(scene::SceneResourcesManager& resources,
              const std::shared_ptr<IDeviceAssets>& deviceResources,
              const std::function<void()>& addFile);

private:
  // Returns true if the texture should be deleted
  static bool renderTexture(const scene::SceneResourcesManager& resources,
                            const core::Image& image,
                            IDeviceAssets& deviceResources);

  NameFilter m_filter;
};

}  // namespace app
