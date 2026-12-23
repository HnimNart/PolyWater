#pragma once

#include <map>
#include <string>
#include <unordered_map>

#include "asset_widgets.hpp"
#include "renderer/shader_manager.hpp"
#include "scene/resources/scene_resources.hpp"
#include "transform_fields.hpp"

namespace app
{

class SelectionEditor;

/**
 * @brief All rows of one instance. Call inside a property table.
 * @return true if the instance changed.
 */
bool instanceFields(shaderio::Instance& instance,
                    const scene::SceneResourcesManager& resources,
                    const std::map<MaterialType, MaterialEntry>& shaderRegistry,
                    CachedField& rotation);

class InstanceEditor
{
public:
  // Clicking an instance selects it, like a click in the viewport.
  bool render(scene::SceneResourcesManager& resources,
              const std::map<MaterialType, MaterialEntry>& shaderRegistry,
              SelectionEditor& selection);

private:
  NameFilter m_filter;
  std::unordered_map<InstanceID, CachedField> m_rotations;
};

}  // namespace app
