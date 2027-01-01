#pragma once

#include "asset_widgets.hpp"
#include "scene/resources/scene_resources.hpp"

namespace app
{

/**
 * @brief All rows of one material. Call inside a property table.
 * @return true if the material changed.
 */
bool materialFields(shaderio::Material& mat,
                    const scene::SceneResourcesManager& resources);

class MaterialEditor
{
public:
  void render(scene::SceneResourcesManager& resources);

private:
  NameFilter m_filter;
};

}  // namespace app
