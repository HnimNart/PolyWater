#pragma once

#include <functional>
#include <map>
#include <vector>

#include "app/elements/selection_picker.hpp"
#include "renderer/shader_manager.hpp"
#include "scene/resources/scene_resources.hpp"

namespace app
{

/**
 * @brief Rows for the material, mesh and shader type of one or more instances.
 * Choosing a value assigns it to all of them. Call inside a property table.
 * @param goTo Called to select the material or mesh.
 */
void connectionFields(
    scene::SceneResourcesManager& resources, const std::vector<InstanceID>& ids,
    const std::map<MaterialType, MaterialEntry>& shaderRegistry,
    const std::function<void(const Selection&)>& goTo);

}  // namespace app
