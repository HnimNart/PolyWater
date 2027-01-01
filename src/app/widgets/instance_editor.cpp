#include "instance_editor.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "asset_widgets.hpp"
#include "property_editor.hpp"
#include "selection_editor.hpp"
#include "shaders/shared/structs.h"

namespace app
{

/**********************************************************/
bool instanceFields(shaderio::Instance& instance,
                    const scene::SceneResourcesManager& resources,
                    const std::map<MaterialType, MaterialEntry>& shaderRegistry,
                    CachedField& rotation)
/**********************************************************/
{
  namespace PE = app;
  bool changed = nameCombo("Material Select", resources.materialMap(),
                           instance.materialIndex);

  int materialIndex = static_cast<int>(instance.materialIndex);
  if (PE::SliderInt("Material ID", &materialIndex, 0,
                    static_cast<int>(resources.getMaterials().size()) - 1))
  {
    instance.materialIndex = static_cast<uint32_t>(materialIndex);
    changed = true;
  }

  const auto shader = shaderRegistry.find(instance.hit_group);
  const auto shaderTypes = [&shaderRegistry]
  {
    std::vector<std::pair<std::string, MaterialType>> types;
    for (const auto& [type, entry] : shaderRegistry)
    {
      types.emplace_back(entry.prettyName, type);
    }
    return types;
  };
  changed |=
      nameCombo("Shader Type",
                shader != shaderRegistry.end() ? shader->second.prettyName : "",
                instance.hit_group, shaderTypes);
  changed |= nameCombo("Mesh", resources.meshMap(), instance.meshIndex);

  const auto& bbox = resources.getMeshFromIdx(instance.meshIndex).bbox;
  changed |= transformFields(instance, bbox, rotation);
  return changed;
}

/**********************************************************/
void InstanceEditor::render(
    scene::SceneResourcesManager& resources,
    const std::map<MaterialType, MaterialEntry>& shaderRegistry,
    SelectionEditor& selection)
/**********************************************************/
{
  namespace PE = app;
  if (!ImGui::CollapsingHeader("Instances", ImGuiTreeNodeFlags_DefaultOpen))
  {
    return;
  }

  m_filter.render("Search instances...");
  ImGui::SameLine();
  if (ImGui::Button("+ Add"))
  {
    ImGui::OpenPopup("Mesh");
  }
  if (ImGui::BeginPopup("Mesh"))
  {
    const auto& meshes = resources.meshMap();
    ImGui::TextDisabled(meshes.empty() ? "Add a mesh first" : "Mesh");
    std::optional<MeshID> mesh;
    if (nameItems(std::map(meshes.begin(), meshes.end()), mesh))
    {
      selection.selectInstance(resources.createInstance(*mesh));
    }
    ImGui::EndPopup();
  }
  ImGui::Separator();

  std::optional<InstanceID> removed;
  for (const auto& [name, id] : resources.instanceMap())
  {
    if (!m_filter.passes(name))
    {
      continue;
    }

    // The part after ### stays the same if the index moves
    const std::string label = fmt::format("{}[{}]###{}", name, id, name);
    const ImGuiTreeNodeFlags flags = selection.isInstanceSelected(id)
                                         ? ImGuiTreeNodeFlags_Selected
                                         : ImGuiTreeNodeFlags_None;
    const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
    if (ImGui::IsItemClicked())
    {
      selection.selectInstance(id);
    }
    if (open)
    {
      PE::begin();
      shaderio::Instance instance = resources.getInstances()[id];
      if (instanceFields(instance, resources, shaderRegistry, m_rotations[id]))
      {
        resources.setInstance(id, instance);
      }
      PE::end();
      if (deleteButton("Delete Instance"))
      {
        removed = id;
      }
      ImGui::TreePop();
    }
  }
  if (removed)
  {
    resources.removeInstance(*removed);
  }
}

}  // namespace app
