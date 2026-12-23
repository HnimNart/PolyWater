#include "selection_editor.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <cfloat>
#include <string>

#include "asset_widgets.hpp"
#include "core/camera.hpp"
#include "instance_editor.hpp"
#include "light_editor.hpp"
#include "material_editor.hpp"
#include "property_editor.hpp"

namespace app
{

/**********************************************************/
void SelectionEditor::select(const Selection& selection)
/**********************************************************/
{
  m_selection = selection;
  m_field = {};
  m_gizmo.cancelDrag();
}

/**********************************************************/
void SelectionEditor::selectInstance(InstanceID id)
/**********************************************************/
{
  select({.type = Selection::Type::eInstance, .index = id});
}

/**********************************************************/
bool SelectionEditor::isInstanceSelected(InstanceID id) const
/**********************************************************/
{
  return m_selection.type == Selection::Type::eInstance &&
         m_selection.index == id;
}

/**********************************************************/
void SelectionEditor::clear()
/**********************************************************/
{
  select({});
}

/**********************************************************/
void SelectionEditor::clearLight()
/**********************************************************/
{
  if (m_selection.type == Selection::Type::ePunctualLight)
  {
    clear();
  }
}

/**********************************************************/
void SelectionEditor::clearInstance()
/**********************************************************/
{
  if (m_selection.type == Selection::Type::eInstance)
  {
    clear();
  }
}

/**********************************************************/
void SelectionEditor::beginFrame(const scene::SceneResourcesManager& resources)
/**********************************************************/
{
  m_view.reset();
  m_gizmo.beginFrame();

  // Removing one shifts the others, so the index may be another one now
  const size_t instanceCount = resources.getInstances().size();
  if (instanceCount < m_instanceCount)
  {
    clearInstance();
  }
  m_instanceCount = instanceCount;
  const size_t lightCount = resources.getPunctualLights().size();
  if (lightCount < m_lightCount)
  {
    clearLight();
  }
  m_lightCount = lightCount;
}

/**********************************************************/
void SelectionEditor::renderHandles(scene::SceneResourcesManager& resources,
                                    const core::CameraManipulator& camera,
                                    ImVec2 viewportMin, ImVec2 viewportSize)
/**********************************************************/
{
  handleKeys();

  m_view = TransformGizmo::View{.view = camera.getViewMatrix(),
                                .proj = camera.getPerspectiveMatrix(),
                                .viewportMin = viewportMin,
                                .viewportSize = viewportSize};
  m_view->proj[1][1] *= -1.0f;  // Undo the Vulkan flip

  if (auto* instance = selectedInstance(resources))
  {
    const auto& bbox = resources.getMeshFromIdx(instance->meshIndex).bbox;
    if (m_gizmo.render(*instance, bbox, *m_view))
    {
      resources.onInstanceChange();
    }
  }
  else if (auto* light = selectedLight(resources))
  {
    if (m_gizmo.render(*light, *m_view))
    {
      resources.onLightChange(scene::LightChangedBitMask::PunctualLightChanged);
    }
  }
}

/**********************************************************/
void SelectionEditor::renderWindow(
    scene::SceneResourcesManager& resources,
    const std::map<MaterialType, MaterialEntry>& shaderRegistry)
/**********************************************************/
{
  auto* instance = selectedInstance(resources);
  auto* light = selectedLight(resources);
  if (!m_view || (!instance && !light))
  {
    return;
  }

  // Not an ImGui popup, which would close on a click in the viewport
  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize |
      ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoFocusOnAppearing |
      ImGuiWindowFlags_NoSavedSettings;
  const float fontSize = ImGui::GetFontSize();
  const float margin = fontSize * 0.5f;
  ImGui::SetNextWindowPos(
      ImVec2(m_view->viewportMin.x + margin, m_view->viewportMin.y + margin),
      ImGuiCond_FirstUseEver);
  // Scrolls instead of growing out of the viewport
  ImGui::SetNextWindowSizeConstraints(
      ImVec2(0.0f, 0.0f),
      ImVec2(FLT_MAX, std::max(m_view->viewportSize.y - 2.0f * margin,
                               fontSize * 10.0f)));

  bool open = true;
  bool changed = false;
  bool materialChanged = false;
  bool remove = m_deletePressed;
  std::optional<MeshID> removedMesh;
  if (ImGui::Begin("Selection", &open, kFlags))
  {
    if (instance)
    {
      const std::string* name =
          findName(resources.instanceMap(), m_selection.index);
      ImGui::TextUnformatted(
          name ? name->c_str()
               : fmt::format("Instance {}", m_selection.index).c_str());
    }
    else
    {
      ImGui::Text("Light %u", m_selection.index);
    }
    m_gizmo.renderTools(light);
    remove |= deleteButton(instance ? "Delete Instance" : "Delete Light");
    if (instance)
    {
      ImGui::SameLine();
      if (deleteMeshButton(resources, instance->meshIndex))
      {
        removedMesh = instance->meshIndex;
      }
    }

    // Fixed widths, because the window takes its size from the tables
    const auto beginTable = [fontSize](const char* label)
    {
      if (!app::begin(label, ImGuiTableFlags_SizingFixedFit))
      {
        return false;
      }
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed,
                              fontSize * 8.0f);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed,
                              fontSize * 16.0f);
      return true;
    };
    if (beginTable("Fields"))
    {
      if (instance)
      {
        changed = instanceFields(*instance, resources, shaderRegistry, m_field);
      }
      else
      {
        changed = lightFields(*light, m_field);
      }
      app::end();
    }
    if (instance)
    {
      materialChanged = renderMaterial(resources, *instance, beginTable);
    }
    ImGui::TextDisabled("Esc to deselect, Del to delete");
  }
  ImGui::End();

  if (materialChanged)
  {
    resources.onMaterialChange();
  }
  if (removedMesh)
  {
    resources.removeMesh(*removedMesh);
  }
  else if (remove && instance)
  {
    resources.removeInstance(m_selection.index);
  }
  else if (changed && instance)
  {
    resources.onInstanceChange();
  }
  else if (changed || remove)
  {
    if (remove)
    {
      auto& lights = resources.getPunctualLights();
      lights.erase(lights.begin() + m_selection.index);
    }
    resources.onLightChange(scene::LightChangedBitMask::PunctualLightChanged);
  }
  if (!open || remove || removedMesh)
  {
    clear();
  }
}

/**********************************************************/
bool SelectionEditor::renderMaterial(
    scene::SceneResourcesManager& resources, const shaderio::Instance& instance,
    const std::function<bool(const char*)>& beginTable)
/**********************************************************/
{
  const MaterialID id = instance.materialIndex;
  if (id >= resources.getMaterials().size())
  {
    return false;
  }
  const std::string* name = findName(resources.materialMap(), id);
  // The part after ### keeps it open if the name changes
  const std::string label =
      fmt::format("Material: {}###Material", name ? *name : std::to_string(id));
  if (!ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
  {
    return false;
  }

  const auto users = std::ranges::count(resources.getInstances(), id,
                                        &shaderio::Instance::materialIndex);
  if (users > 1)
  {
    ImGui::TextDisabled("Shared by %td instances", users);
  }
  bool changed = false;
  if (beginTable("MaterialFields"))
  {
    changed = materialFields(resources.getMaterials()[id], resources);
    app::end();
  }
  return changed;
}

/**********************************************************/
shaderio::Instance*
SelectionEditor::selectedInstance(scene::SceneResourcesManager& resources)
/**********************************************************/
{
  auto& instances = resources.getInstances();
  if (m_selection.type != Selection::Type::eInstance ||
      m_selection.index >= instances.size())
  {
    return nullptr;
  }
  return &instances[m_selection.index];
}

/**********************************************************/
shaderio::PunctualLight*
SelectionEditor::selectedLight(scene::SceneResourcesManager& resources)
/**********************************************************/
{
  auto& lights = resources.getPunctualLights();
  if (m_selection.type != Selection::Type::ePunctualLight ||
      m_selection.index >= lights.size())
  {
    return nullptr;
  }
  return &lights[m_selection.index];
}

/**********************************************************/
void SelectionEditor::handleKeys()
/**********************************************************/
{
  // ImGui closes popups on Escape before this runs, so also check last frame
  const bool popupOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
  const bool available = !ImGui::GetIO().WantTextInput && !popupOpen &&
                         !m_popupWasOpen && !TransformGizmo::isDragging();
  if (available && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
  {
    clear();
  }
  m_deletePressed = available && !ImGui::IsAnyItemActive() &&
                    ImGui::IsKeyPressed(ImGuiKey_Delete, false);
  m_popupWasOpen = popupOpen;
}

}  // namespace app
