#include "meshes_editor.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <optional>

#include "property_editor.hpp"
#include "selection_editor.hpp"
#include "shaders/shared/structs.h"

namespace app
{

/**********************************************************/
void MeshEditor::render(scene::SceneResourcesManager& resources,
                        SelectionEditor& selection,
                        const std::function<void()>& addFile)
/**********************************************************/
{
  namespace PE = app;
  if (!ImGui::CollapsingHeader("Meshes", ImGuiTreeNodeFlags_DefaultOpen))
  {
    return;
  }

  m_filter.render("Search meshes...");
  ImGui::SameLine();
  if (ImGui::Button("+ Add"))
  {
    addFile();
  }
  ImGui::Separator();

  std::optional<MeshID> removed;
  const auto& meshes = resources.getMeshes();
  for (const auto& [name, id] : resources.meshMap())
  {
    if (id >= meshes.size() || !m_filter.passes(name))
    {
      continue;
    }

    std::string label = fmt::format("{}##mesh_{}", name, id);
    if (ImGui::TreeNode(label.c_str()))
    {
      const auto& mesh = meshes[id];
      const shaderio::BoundingBox& bbox = mesh.bbox;
      PE::begin();
      PE::Text("Mesh ID", fmt::format("{}", id).c_str());
      PE::Text("Vertices",
               fmt::format("{}", mesh.triMesh.positions.count).c_str());
      PE::Text("Indices",
               fmt::format("{}", mesh.triMesh.indices.count).c_str());
      PE::Text("BBox Min", fmt::format("{:.1f}, {:.1f}, {:.1f}", bbox.min.x,
                                       bbox.min.y, bbox.min.z)
                               .c_str());
      PE::Text("BBox Max", fmt::format("{:.1f}, {:.1f}, {:.1f}", bbox.max.x,
                                       bbox.max.y, bbox.max.z)
                               .c_str());
      PE::end();
      if (ImGui::Button("Add Instance"))
      {
        selection.selectInstance(resources.createInstance(id));
      }
      ImGui::SameLine();
      if (deleteMeshButton(resources, id))
      {
        removed = id;
      }
      ImGui::TreePop();
    }
  }
  if (removed)
  {
    resources.removeMesh(*removed);
  }
}

}  // namespace app
