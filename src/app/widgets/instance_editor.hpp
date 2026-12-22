#pragma once

#include <map>
#include <string>
#include <unordered_map>

#include "renderer/shader_manager.hpp"
#include "scene/resources/scene_resources.hpp"
#include "transform_fields.hpp"

namespace app
{

// Finds the name of a mesh, material or instance, or nullptr if it has none.
const std::string*
findName(const std::unordered_map<std::string, uint32_t>& names, uint32_t id);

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
  bool render(scene::SceneResourcesManager&                            resources,
              const std::map<MaterialType, MaterialEntry>& shaderRegistry);

private:
  char m_search[128] = {};
  std::unordered_map<InstanceID, CachedField> m_rotations;
};

}  // namespace app
