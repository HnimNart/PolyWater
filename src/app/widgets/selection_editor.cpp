#include "selection_editor.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <cfloat>
#include <string>

#include "core/camera.hpp"
#include "instance_editor.hpp"
#include "light_editor.hpp"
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
void SelectionEditor::beginFrame(const scene::SceneResourcesManager& resources)
/**********************************************************/
{
  m_view.reset();
  m_gizmo.beginFrame();

  // Removing a light shifts the others, so the index may be another light
  const int lightCount = resources.data().sceneInfo.light.punctual.numLights;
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
  handleDeselectKey();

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
  bool remove = false;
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

    // Fixed widths, because the window takes its size from the table
    if (app::begin("Fields", ImGuiTableFlags_SizingFixedFit))
    {
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed,
                              fontSize * 16.0f);
      if (instance)
      {
        changed = instanceFields(*instance, resources, shaderRegistry, m_field);
      }
      else
      {
        changed = lightFields(*light, m_field);
        remove = app::entry("Light", [] { return ImGui::Button("Remove"); });
      }
      app::end();
    }
    ImGui::TextDisabled("Esc to deselect");
  }
  ImGui::End();

  if (remove)
  {
    removeLight(resources.sceneInfo().light.punctual,
                static_cast<int>(m_selection.index));
  }
  if (instance && changed)
  {
    resources.onInstanceChange();
  }
  else if (changed || remove)
  {
    resources.onLightChange(scene::LightChangedBitMask::PunctualLightChanged);
  }
  if (!open || remove)
  {
    clear();
  }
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
  auto& lights = resources.sceneInfo().light.punctual;
  if (m_selection.type != Selection::Type::ePunctualLight ||
      static_cast<int>(m_selection.index) >= lights.numLights)
  {
    return nullptr;
  }
  return &lights.lights[m_selection.index];
}

/**********************************************************/
void SelectionEditor::handleDeselectKey()
/**********************************************************/
{
  // ImGui closes popups on Escape before this runs, so also check last frame
  const bool popupOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
      !ImGui::GetIO().WantTextInput && !popupOpen && !m_popupWasOpen &&
      !TransformGizmo::isDragging())
  {
    clear();
  }
  m_popupWasOpen = popupOpen;
}

}  // namespace app
