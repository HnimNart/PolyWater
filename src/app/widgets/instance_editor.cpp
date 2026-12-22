#include "instance_editor.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <string>
#include <utility>

#include "property_editor.hpp"
#include "shaders/shared/structs.h"

namespace
{

/**********************************************************/
template <typename Names, typename Id, typename GetName>
bool nameCombo(const char* label, const std::string& preview,
               const Names& names, Id& current, const GetName& getName)
/**********************************************************/
{
  const auto combo = [&]
  {
    if (!ImGui::BeginCombo("##hidden", preview.c_str(),
                           ImGuiComboFlags_HeightLargest))
    {
      return false;
    }
    bool changed = false;
    int row = 0;
    for (const auto& item : names)
    {
      const auto& [name, id] = getName(item);
      const bool selected = id == current;
      ImGui::PushID(row++);
      if (ImGui::Selectable(name.c_str(), selected) && !selected)
      {
        current = id;
        changed = true;
      }
      if (selected)
      {
        ImGui::SetItemDefaultFocus();
      }
      ImGui::PopID();
    }
    ImGui::EndCombo();
    return changed;
  };
  return app::entry(label, combo);
}

}  // namespace

namespace app
{

/**********************************************************/
const std::string*
findName(const std::unordered_map<std::string, uint32_t>& names, uint32_t id)
/**********************************************************/
{
  for (const auto& [name, itemId] : names)
  {
    if (itemId == id)
    {
      return &name;
    }
  }
  return nullptr;
}

/**********************************************************/
bool instanceFields(shaderio::Instance& instance,
                    const scene::SceneResourcesManager& resources,
                    const std::map<MaterialType, MaterialEntry>& shaderRegistry,
                    CachedField& rotation)
/**********************************************************/
{
  namespace PE = app;
  const std::string* material =
      findName(resources.materialMap(), instance.materialIndex);
  bool changed =
      nameCombo("Material Select", material ? *material : "",
                resources.materialMap(), instance.materialIndex,
                [](const auto& item) -> const auto& { return item; });

  int materialIndex = static_cast<int>(instance.materialIndex);
  if (PE::SliderInt("Material ID", &materialIndex, 0,
                    static_cast<int>(resources.getMaterials().size()) - 1))
  {
    instance.materialIndex = static_cast<uint32_t>(materialIndex);
    changed = true;
  }

  const auto shader = shaderRegistry.find(instance.hit_group);
  changed |=
      nameCombo("Shader Type",
                shader != shaderRegistry.end() ? shader->second.prettyName : "",
                shaderRegistry, instance.hit_group, [](const auto& item)
                { return std::pair(item.second.prettyName, item.first); });

  const std::string* meshName =
      findName(resources.meshMap(), instance.meshIndex);
  PE::Text("Mesh Name", meshName ? *meshName : "Unknown");
  int meshIndex = static_cast<int>(instance.meshIndex);
  if (PE::SliderInt(
          "Mesh ID", &meshIndex, 0,
          std::max(0, static_cast<int>(resources.getMeshes().size()) - 1)))
  {
    instance.meshIndex = static_cast<uint32_t>(meshIndex);
    changed = true;
  }

  const auto& bbox = resources.getMeshFromIdx(instance.meshIndex).bbox;
  changed |= transformFields(instance, bbox, rotation);
  return changed;
}

/**********************************************************/
bool InstanceEditor::render(
    scene::SceneResourcesManager& resources,
    const std::map<MaterialType, MaterialEntry>& shaderRegistry)
/**********************************************************/
{
  namespace PE = app;
  auto& instances = resources.getInstances();
  const auto& instanceMap = resources.instanceMap();

  bool changed = false;
  if (ImGui::CollapsingHeader("Instances", ImGuiTreeNodeFlags_DefaultOpen))
  {
    ImGui::InputTextWithHint("##InstSearch", "Search instances...", m_search,
                             IM_ARRAYSIZE(m_search));

    ImGui::SameLine();
    if (ImGui::Button("+ Add"))
    {
      shaderio::Instance newInst;
      newInst.materialIndex = 0;
      newInst.meshIndex = 0;
      newInst.hit_group = MaterialType::eDiffuse;

      resources.addInstance(std::move(newInst));
      changed = true;
    }
    ImGui::Separator();

    std::string searchStr = m_search;
    std::transform(searchStr.begin(), searchStr.end(), searchStr.begin(),
                   ::tolower);

    for (const auto& [name, id] : instanceMap)
    {
      if (id >= instances.size())
        continue;

      std::string nameLower = name;
      std::transform(nameLower.begin(), nameLower.end(), nameLower.begin(),
                     ::tolower);
      if (!searchStr.empty() && nameLower.find(searchStr) == std::string::npos)
        continue;

      std::string label = fmt::format("{}[{}]##{}", name, id, id);
      if (ImGui::TreeNode(label.c_str()))
      {
        auto& inst = instances[id];
        PE::begin();
        changed |=
            instanceFields(inst, resources, shaderRegistry, m_rotations[id]);
        PE::end();
        ImGui::TreePop();
      }
    }
  }

  return changed;
}

}  // namespace app
