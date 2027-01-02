#pragma once

#include "backend/interfaces/device_assets_interface.hpp"
#include "core/image.hpp"
#include "scene/resources/scene_resources.hpp"

namespace app
{

/**
 * @brief Preview, details and delete button of one texture.
 * @return true if the texture should be deleted.
 */
bool textureWidget(const scene::SceneResourcesManager& resources,
                   const core::Image& image, IDeviceAssets& deviceResources);

}  // namespace app
