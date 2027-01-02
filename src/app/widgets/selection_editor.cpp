#include "selection_editor.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <utility>

#include "asset_widgets.hpp"
#include "core/camera.hpp"
#include "fonts.hpp"

namespace
{

constexpr size_t kMaxHistory = 100;

/**********************************************************/
bool exists(const app::Selection& selection,
            const scene::SceneResourcesManager& resources)
/**********************************************************/
{
  using Type = app::Selection::Type;
  switch (selection.type)
  {
    case Type::eInstance:
      return selection.index < resources.getInstances().size();
    case Type::ePunctualLight:
      return selection.index < resources.getPunctualLights().size();
    case Type::eMaterial:
      return selection.index < resources.getMaterials().size();
    case Type::eMesh:
      return app::findName(resources.meshMap(), selection.index) != nullptr;
    case Type::eTexture:
      return app::findName(resources.textureMap(), selection.index) != nullptr;
    default:
      return true;
  }
}

}  // namespace

namespace app
{

/**********************************************************/
const char* selectionIcon(Selection::Type type)
/**********************************************************/
{
  switch (type)
  {
    case Selection::Type::eInstance:
      return ICON_MS_DEPLOYED_CODE;
    case Selection::Type::ePunctualLight:
      return ICON_MS_LIGHTBULB;
    case Selection::Type::eMaterial:
      return ICON_MS_PALETTE;
    case Selection::Type::eMesh:
      return ICON_MS_CATEGORY;
    case Selection::Type::eTexture:
      return ICON_MS_IMAGE;
    case Selection::Type::eSceneInfo:
      return ICON_MS_INFO;
    case Selection::Type::eCamera:
      return ICON_MS_PHOTO_CAMERA;
    case Selection::Type::eEnvironment:
      return ICON_MS_PUBLIC;
    default:
      return "";
  }
}

/**********************************************************/
const char* selectionKind(Selection::Type type)
/**********************************************************/
{
  switch (type)
  {
    case Selection::Type::eInstance:
      return "Instance";
    case Selection::Type::ePunctualLight:
      return "Light";
    case Selection::Type::eMaterial:
      return "Material";
    case Selection::Type::eMesh:
      return "Mesh";
    case Selection::Type::eTexture:
      return "Texture";
    case Selection::Type::eSceneInfo:
      return "Scene info";
    case Selection::Type::eCamera:
      return "Camera";
    case Selection::Type::eEnvironment:
      return "Environment";
    default:
      return "";
  }
}

/**********************************************************/
void SelectionEditor::change(const Selection& selection,
                             std::vector<InstanceID> ids)
/**********************************************************/
{
  m_selection = selection;
  m_instances = std::move(ids);
  ++m_revision;
  m_gizmo.cancelDrag();
}

/**********************************************************/
void SelectionEditor::select(const Selection& selection)
/**********************************************************/
{
  const bool instance = selection.type == Selection::Type::eInstance;
  change(selection,
         instance ? std::vector{selection.index} : std::vector<InstanceID>{});
  m_recordPending = true;
  m_replaceEntry = false;
}

/**********************************************************/
void SelectionEditor::selectInstances(std::vector<InstanceID> ids)
/**********************************************************/
{
  if (ids.empty())
  {
    clear();
    return;
  }
  const bool replace = m_instances.size() > 1;
  const InstanceID first = ids.front();
  change({.type = Selection::Type::eInstance, .index = first}, std::move(ids));
  m_recordPending = true;
  m_replaceEntry = replace;
}

/**********************************************************/
void SelectionEditor::toggleInstance(InstanceID id)
/**********************************************************/
{
  std::vector<InstanceID> ids = m_instances;
  const auto it = std::ranges::lower_bound(ids, id);
  if (it != ids.end() && *it == id)
  {
    ids.erase(it);
  }
  else
  {
    ids.insert(it, id);
  }
  selectInstances(std::move(ids));
}

/**********************************************************/
void SelectionEditor::clear()
/**********************************************************/
{
  change({}, {});
}

/**********************************************************/
void SelectionEditor::clearLight()
/**********************************************************/
{
  if (m_selection.type == Selection::Type::ePunctualLight)
  {
    clear();
  }
  // Lights have no name, so an index may be another light now
  const auto isLight = [](const HistoryEntry& entry)
  { return entry.selection.type == Selection::Type::ePunctualLight; };
  const size_t shown = std::min(m_historyIndex + 1, m_history.size());
  const size_t removed = static_cast<size_t>(
      std::count_if(m_history.begin(), m_history.begin() + shown, isLight));
  std::erase_if(m_history, isLight);
  m_historyIndex -= std::min(removed, m_historyIndex);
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
void SelectionEditor::reset()
/**********************************************************/
{
  clear();
  m_history.clear();
  m_historyIndex = 0;
}

/**********************************************************/
void SelectionEditor::record(const scene::SceneResourcesManager& resources)
/**********************************************************/
{
  m_recordPending = false;
  if (m_selection.type == Selection::Type::eNone)
  {
    return;
  }

  HistoryEntry entry{.selection = m_selection, .instances = {}};
  if (!m_instances.empty())
  {
    entry.selection.index = 0;  // The names count
    const auto names = namesById(resources.instanceMap());
    for (const InstanceID id : m_instances)
    {
      entry.instances.push_back(*names[id]);
    }
  }
  if (!m_history.empty())
  {
    if (m_history[m_historyIndex] == entry)
    {
      return;
    }
    // A new selection replaces the ones that were left with back
    m_history.resize(m_historyIndex + (m_replaceEntry ? 0 : 1));
  }
  m_history.push_back(std::move(entry));
  if (m_history.size() > kMaxHistory)
  {
    m_history.erase(m_history.begin());
  }
  m_historyIndex = m_history.size() - 1;
}

/**********************************************************/
std::optional<size_t>
SelectionEditor::findStep(const scene::SceneResourcesManager& resources,
                          Direction direction) const
/**********************************************************/
{
  // With nothing selected, back returns to the last selection
  const bool stay = m_selection.type == Selection::Type::eNone &&
                    direction == Direction::eBack;
  const auto step = static_cast<ptrdiff_t>(direction);
  const auto size = static_cast<ptrdiff_t>(m_history.size());
  for (ptrdiff_t i = static_cast<ptrdiff_t>(m_historyIndex) + (stay ? 0 : step);
       i >= 0 && i < size; i += step)
  {
    const HistoryEntry& entry = m_history[i];
    const bool found =
        entry.instances.empty()
            ? exists(entry.selection, resources)
            : std::ranges::any_of(
                  entry.instances, [&resources](const std::string& name)
                  { return resources.instanceMap().contains(name); });
    if (found)
    {
      return static_cast<size_t>(i);
    }
  }
  return std::nullopt;
}

/**********************************************************/
bool SelectionEditor::canStep(const scene::SceneResourcesManager& resources,
                              Direction direction) const
/**********************************************************/
{
  return findStep(resources, direction).has_value();
}

/**********************************************************/
void SelectionEditor::step(const scene::SceneResourcesManager& resources,
                           Direction direction)
/**********************************************************/
{
  const auto index = findStep(resources, direction);
  if (!index)
  {
    return;
  }
  m_historyIndex = *index;
  m_recordPending = false;

  const HistoryEntry& entry = m_history[*index];
  Selection selection = entry.selection;
  std::vector<InstanceID> ids;
  for (const std::string& name : entry.instances)
  {
    const auto it = resources.instanceMap().find(name);
    if (it != resources.instanceMap().end())
    {
      ids.push_back(it->second);
    }
  }
  if (!ids.empty())
  {
    std::ranges::sort(ids);
    selection.index = ids.front();
  }
  change(selection, std::move(ids));
}

/**********************************************************/
bool SelectionEditor::isSelected(const Selection& selection) const
/**********************************************************/
{
  return selection.type == Selection::Type::eInstance
             ? std::ranges::binary_search(m_instances, selection.index)
             : selection == m_selection;
}

/**********************************************************/
void SelectionEditor::assignMaterial(scene::SceneResourcesManager& resources,
                                     InstanceID target,
                                     MaterialID material) const
/**********************************************************/
{
  const bool selected =
      isSelected({.type = Selection::Type::eInstance, .index = target});
  resources.editInstances(selected ? m_instances : std::vector{target},
                          [material](shaderio::Instance& instance)
                          { instance.materialIndex = material; });
}

/**********************************************************/
void SelectionEditor::removeSelected(scene::SceneResourcesManager& resources)
/**********************************************************/
{
  switch (m_selection.type)
  {
    case Selection::Type::eInstance:
      resources.removeInstances(m_instances);
      break;
    case Selection::Type::ePunctualLight:
      resources.removePunctualLight(m_selection.index);
      break;
    case Selection::Type::eMesh:
      resources.removeMesh(m_selection.index);
      break;
    case Selection::Type::eTexture:
      resources.removeTexture(m_selection.index);
      break;
    default:
      return;
  }
  clear();
}

/**********************************************************/
void SelectionEditor::beginFrame(const scene::SceneResourcesManager& resources)
/**********************************************************/
{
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

  if (!exists(m_selection, resources))
  {
    clear();
  }
  if (m_recordPending)
  {
    record(resources);
  }
}

/**********************************************************/
void SelectionEditor::renderHandles(scene::SceneResourcesManager& resources,
                                    const core::CameraManipulator& camera,
                                    ImVec2 viewportMin, ImVec2 viewportSize)
/**********************************************************/
{
  handleKeys(resources);

  TransformGizmo::View view{.view = camera.getViewMatrix(),
                            .proj = camera.getPerspectiveMatrix(),
                            .viewportMin = viewportMin,
                            .viewportSize = viewportSize};
  view.proj[1][1] *= -1.0f;  // Undo the Vulkan flip

  if (m_instances.size() == 1)
  {
    shaderio::Instance instance = resources.getInstances()[m_instances[0]];
    const auto& bbox = resources.getMeshFromIdx(instance.meshIndex).bbox;
    if (m_gizmo.render(instance, bbox, view))
    {
      resources.setInstance(m_instances[0], instance);
    }
  }
  else if (const auto* selected = selectedLight(resources))
  {
    shaderio::PunctualLight light = *selected;
    if (m_gizmo.render(light, view))
    {
      resources.setPunctualLight(m_selection.index, light);
    }
  }
}

/**********************************************************/
void SelectionEditor::renderTools(const scene::SceneResourcesManager& resources)
/**********************************************************/
{
  m_gizmo.renderTools(selectedLight(resources));
}

/**********************************************************/
const shaderio::PunctualLight* SelectionEditor::selectedLight(
    const scene::SceneResourcesManager& resources) const
/**********************************************************/
{
  return m_selection.type == Selection::Type::ePunctualLight
             ? &resources.getPunctualLights()[m_selection.index]
             : nullptr;
}

/**********************************************************/
void SelectionEditor::handleKeys(scene::SceneResourcesManager& resources)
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
  const bool canDelete = m_selection.type == Selection::Type::eInstance ||
                         m_selection.type == Selection::Type::ePunctualLight;
  if (available && canDelete && !ImGui::IsAnyItemActive() &&
      ImGui::IsKeyPressed(ImGuiKey_Delete, false))
  {
    removeSelected(resources);
  }
  if (!m_instances.empty() || selectedLight(resources))
  {
    m_gizmo.handleKeys(selectedLight(resources));
  }
  m_popupWasOpen = popupOpen;
}

}  // namespace app
