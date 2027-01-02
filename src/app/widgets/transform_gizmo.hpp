#pragma once

#include <imgui/imgui.h>

#include <cstdint>

#include <glm/glm.hpp>

#include "shaders/shared/structs.h"

namespace app
{

// Move/rotate/scale handles for the selected object, drawn over the viewport.
class TransformGizmo
{
public:
  enum class Operation : uint8_t
  {
    eTranslate,
    eRotate,
    eScale
  };

  struct View
  {
    glm::mat4 view;
    glm::mat4 proj;  // Y-up projection, not the flipped Vulkan one
    ImVec2 viewportMin;
    ImVec2 viewportSize;
  };

  // Call once per UI frame, before the viewport window is opened.
  void beginFrame();

  // Drops a drag in progress. Call when the object is no longer selected.
  void cancelDrag();

  /**
   * @brief Edits an instance around the center of its mesh bounds.
   * @return true if the instance changed this frame.
   */
  bool render(shaderio::Instance& instance, const shaderio::BoundingBox& bbox,
              const View& view);

  /**
   * @brief Moves a point or spot light, or aims a spot light. Directional
   * lights have no handles.
   * @return true if the light changed this frame.
   */
  bool render(shaderio::PunctualLight& light, const View& view);

  // Tool buttons. Tools the light does not support are disabled. Pass nullptr
  // if an instance is selected.
  void renderTools(const shaderio::PunctualLight* light);

  // The 1/2/3 shortcuts for the tools. Call once per frame.
  void handleKeys(const shaderio::PunctualLight* light);

  // True if the mouse is on, or dragging, a handle drawn this frame.
  [[nodiscard]] bool isHovered() const;

  // True while a handle is being dragged.
  [[nodiscard]] static bool isDragging();

private:
  [[nodiscard]] Operation
  lightOperation(const shaderio::PunctualLight& light) const;
  bool manipulate(Operation operation, const View& view, glm::mat4& matrix);

  Operation m_operation = Operation::eTranslate;
  bool m_worldSpace = true;
  bool m_visible = false;
  static bool s_dragging;  // There is one mouse, so all gizmos share it
};

}  // namespace app
