#include "instance_editor.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "asset_widgets.hpp"
#include "shaders/shared/structs.h"

namespace app
{

/**********************************************************/
void connectionFields(
    scene::SceneResourcesManager& resources, const std::vector<InstanceID>& ids,
    const std::map<MaterialType, MaterialEntry>& shaderRegistry,
    const std::function<void(const Selection&)>& goTo)
/**********************************************************/
{
  const auto row = [&]<typename T>(const char* label, const char* plural,
                                   T shaderio::Instance::* member,
                                   const auto& nameOf, const auto& getItems,
                                   Selection::Type type = {})
  {
    std::set<T> values;
    for (const InstanceID id : ids)
    {
      values.insert(resources.getInstances()[id].*member);
    }
    std::optional<T> current;
    std::string preview = fmt::format("Mixed ({} {})", values.size(), plural);
    std::function<void()> goToValue;
    if (values.size() == 1)
    {
      current = *values.begin();
      preview = nameOf(*current);
      if (type != Selection::Type::eNone)
      {
        goToValue = [&goTo, type, index = uint32_t(*current)]
        { goTo({.type = type, .index = index}); };
      }
    }
    if (nameCombo(label, preview, current, getItems, goToValue))
    {
      resources.editInstances(ids, [&](shaderio::Instance& instance)
                              { instance.*member = *current; });
    }
  };

  const auto assetRow = [&](const char* label, const char* plural,
                            uint32_t shaderio::Instance::* member,
                            const auto& names, Selection::Type type)
  {
    const auto nameOf = [&names](uint32_t id)
    {
      const std::string* name = findName(names, id);
      return name ? *name : std::string();
    };
    const auto sorted = [&names]
    { return std::map(names.begin(), names.end()); };
    row(label, plural, member, nameOf, sorted, type);
  };
  assetRow("Material", "materials", &shaderio::Instance::materialIndex,
           resources.materialMap(), Selection::Type::eMaterial);
  assetRow("Mesh", "meshes", &shaderio::Instance::meshIndex,
           resources.meshMap(), Selection::Type::eMesh);

  const auto shaderName = [&shaderRegistry](MaterialType type)
  {
    const auto shader = shaderRegistry.find(type);
    return shader != shaderRegistry.end() ? shader->second.prettyName : "";
  };
  const auto shaderTypes = [&shaderRegistry]
  {
    std::vector<std::pair<std::string, MaterialType>> types;
    for (const auto& [type, entry] : shaderRegistry)
    {
      types.emplace_back(entry.prettyName, type);
    }
    return types;
  };
  row("Shader Type", "types", &shaderio::Instance::hit_group, shaderName,
      shaderTypes);
}

}  // namespace app
