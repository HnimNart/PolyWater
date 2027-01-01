#pragma once

#include <functional>
#include <map>
#include <optional>

#include "app/elements/selection_picker.hpp"
#include "renderer/shader_manager.hpp"
#include "scene/resources/scene_resources.hpp"
#include "transform_fields.hpp"
#include "transform_gizmo.hpp"

// Forward declarations
namespace core
{
class CameraManipulator;
}

namespace app
{

// Edits the object selected in the viewport, with handles drawn over the scene
// and a floating window with the same fields as the side panels.
class SelectionEditor
{
public:
  void select(const Selection& selection);
  void selectInstance(InstanceID id);
  [[nodiscard]] bool isInstanceSelected(InstanceID id) const;
  void clear();
  void clearLight();     // Keeps a selected instance
  void clearInstance();  // Keeps a selected light

  // Call once per UI frame, before the viewport window is opened.
  void beginFrame(const scene::SceneResourcesManager& resources);

  // Draws the handles. Call last inside the viewport window.
  void renderHandles(scene::SceneResourcesManager& resources,
                     const core::CameraManipulator& camera, ImVec2 viewportMin,
                     ImVec2 viewportSize);

  // Call after the viewport window was ended. Only shown with the handles.
  void
  renderWindow(scene::SceneResourcesManager& resources,
               const std::map<MaterialType, MaterialEntry>& shaderRegistry);

  // True if the mouse is on, or dragging, a handle.
  [[nodiscard]] bool isGizmoHovered() const { return m_gizmo.isHovered(); }

private:
  // Copy of the selected object, or nothing if there is none of that type
  [[nodiscard]] std::optional<shaderio::Instance>
  selectedInstance(const scene::SceneResourcesManager& resources) const;
  [[nodiscard]] std::optional<shaderio::PunctualLight>
  selectedLight(const scene::SceneResourcesManager& resources) const;
  void handleKeys();
  void renderMaterial(scene::SceneResourcesManager& resources,
                      const shaderio::Instance& instance,
                      const std::function<bool(const char*)>& beginTable);

  Selection m_selection{};
  TransformGizmo m_gizmo;
  std::optional<TransformGizmo::View> m_view;  // Set if drawn this frame
  CachedField m_field;  // Rotation or direction being edited
  size_t m_instanceCount = 0;
  size_t m_lightCount = 0;
  bool m_popupWasOpen = false;
  bool m_deletePressed = false;  // Delete key, this frame
};

}  // namespace app
