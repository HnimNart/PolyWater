#pragma once

#include <functional>

#include "scene/resources/scene_resources.hpp"

namespace app
{

/**
 * @brief All rows of one material. Call inside a property table.
 * @param goTo Called to select a texture of the material.
 * @return true if the material changed.
 */
bool materialFields(shaderio::Material& mat,
                    const scene::SceneResourcesManager& resources,
                    const std::function<void(TextureID)>& goTo);

}  // namespace app
