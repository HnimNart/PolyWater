#include "transform_gizmo.hpp"

#include <imgui/imgui_internal.h>
#include <imguizmo/ImGuizmo.h>

#include <glm/gtc/type_ptr.hpp>

#include "core/math.hpp"
#include "transform_fields.hpp"
#include "window.hpp"

namespace
{

constexpr glm::vec3 kDefaultLightDirection{0.0f, -1.0f, 0.0f};

struct Tool
{
  app::TransformGizmo::Operation operation;
  const char* label;
  ImGuiKey key;
};
constexpr Tool kTools[] = {
    {app::TransformGizmo::Operation::eTranslate, "Move (1)", ImGuiKey_1},
    {app::TransformGizmo::Operation::eRotate, "Rotate (2)", ImGuiKey_2},
    {app::TransformGizmo::Operation::eScale, "Scale (3)", ImGuiKey_3}};

/**********************************************************/
ImGuizmo::OPERATION toImGuizmo(app::TransformGizmo::Operation operation)
/**********************************************************/
{
  switch (operation)
  {
    case app::TransformGizmo::Operation::eRotate:
      return ImGuizmo::ROTATE;
    case app::TransformGizmo::Operation::eScale:
      return ImGuizmo::SCALE;
    default:
      return ImGuizmo::TRANSLATE;
  }
}

/**********************************************************/
const char* unsupportedReason(const shaderio::PunctualLight& light,
                              app::TransformGizmo::Operation operation)
/**********************************************************/
{
  using Operation = app::TransformGizmo::Operation;
  if (light.type == shaderio::LightType::eDirectional)
  {
    return "Directional lights have no handles. Edit the direction below.";
  }
  if (operation == Operation::eScale)
  {
    return "Lights have no size.";
  }
  if (operation == Operation::eRotate &&
      light.type != shaderio::LightType::eSpot)
  {
    return "Point lights shine the same in all directions.";
  }
  return nullptr;
}

}  // namespace

namespace app
{

bool TransformGizmo::s_dragging = false;

/**********************************************************/
void TransformGizmo::beginFrame()
/**********************************************************/
{
  // ImGuizmo keeps a drag while the handles are hidden, and would continue it
  // when they are back
  if (s_dragging && !m_visible)
  {
    cancelDrag();
  }
  m_visible = false;
  ImGuizmo::BeginFrame();
}

/**********************************************************/
void TransformGizmo::cancelDrag()
/**********************************************************/
{
  s_dragging = false;
  // ImGuizmo only ends a drag when it draws the handles again. Disabling it is
  // its way to drop the drag without that.
  ImGuizmo::Enable(false);
  ImGuizmo::Enable(true);
}

/**********************************************************/
void TransformGizmo::renderTools(const shaderio::PunctualLight* light)
/**********************************************************/
{
  // Switching tools mid-drag would apply the drag to the wrong operation
  const bool dragging = isDragging();
  const Operation active = light ? lightOperation(*light) : m_operation;
  for (const Tool& tool : kTools)
  {
    const char* reason =
        light ? unsupportedReason(*light, tool.operation) : nullptr;
    ImGui::BeginDisabled(dragging || reason);
    const bool clicked =
        ImGui::RadioButton(tool.label, !reason && active == tool.operation);
    ImGui::EndDisabled();
    if (reason)
    {
      ImGui::SetItemTooltip("%s", reason);
    }
    else if (clicked)
    {
      m_operation = tool.operation;
    }
    ImGui::SameLine();
  }

  ImGui::BeginDisabled(dragging);
  if (ImGui::Button(m_worldSpace ? "World###Space" : "Local###Space"))
  {
    m_worldSpace = !m_worldSpace;
  }
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("Axes used to move and rotate. Scale is always local.");
}

/**********************************************************/
void TransformGizmo::handleKeys(const shaderio::PunctualLight* light)
/**********************************************************/
{
  if (isDragging() || ImGui::GetIO().WantTextInput ||
      !(isWindowHovered(ImGui::FindWindowByName("Inspector")) ||
        isWindowHovered(ImGui::FindWindowByName("Viewport"))))
  {
    return;
  }
  for (const Tool& tool : kTools)
  {
    if (ImGui::IsKeyPressed(tool.key, false) &&
        !(light && unsupportedReason(*light, tool.operation)))
    {
      m_operation = tool.operation;
    }
  }
}

/**********************************************************/
bool TransformGizmo::render(shaderio::Instance& instance,
                            const shaderio::BoundingBox& bbox, const View& view)
/**********************************************************/
{
  const glm::vec3 pivot = transformPivot(bbox);
  glm::vec3 worldPivot = core::pivotToWorld(
      instance.translation, instance.rotation, instance.scale, pivot);
  const glm::mat3 axes = glm::mat3_cast(core::toQuat(instance.rotation));

  const glm::vec3 gizmoScale =
      m_operation == Operation::eScale ? instance.scale : glm::vec3(1.0f);
  glm::mat4 matrix =
      core::composeTransform(worldPivot, instance.rotation, gizmoScale);
  if (!manipulate(m_operation, view, matrix))
  {
    return false;
  }

  switch (m_operation)
  {
    case Operation::eTranslate:
      worldPivot = glm::vec3(matrix[3]);
      break;
    case Operation::eRotate:
      instance.rotation =
          core::fromQuat(glm::normalize(glm::quat_cast(glm::mat3(matrix))));
      break;
    case Operation::eScale:
      for (int i = 0; i < 3; ++i)
      {
        // Project on the axis to keep the sign of mirrored instances
        const float scale = glm::dot(glm::vec3(matrix[i]), axes[i]);
        instance.scale[i] = clampScale(scale);
      }
      break;
  }

  instance.translation = core::translationForPivot(
      worldPivot, instance.rotation, instance.scale, pivot);
  return true;
}

/**********************************************************/
bool TransformGizmo::render(shaderio::PunctualLight& light, const View& view)
/**********************************************************/
{
  if (light.type == shaderio::LightType::eDirectional)
  {
    return false;
  }

  const Operation operation = lightOperation(light);
  const bool rotate = operation == Operation::eRotate;
  const glm::vec3 direction = glm::length(light.direction) > 1e-4f
                                  ? glm::normalize(light.direction)
                                  : kDefaultLightDirection;
  const glm::quat rotation = glm::rotation(kDefaultLightDirection, direction);

  glm::mat4 matrix = core::composeTransform(
      light.position, core::fromQuat(rotation), glm::vec3(1.0f));
  if (!manipulate(operation, view, matrix))
  {
    return false;
  }

  if (rotate)
  {
    light.direction =
        glm::normalize(glm::mat3(matrix) * kDefaultLightDirection);
  }
  else
  {
    light.position = glm::vec3(matrix[3]);
  }
  return true;
}

/**********************************************************/
TransformGizmo::Operation
TransformGizmo::lightOperation(const shaderio::PunctualLight& light) const
/**********************************************************/
{
  return unsupportedReason(light, m_operation) ? Operation::eTranslate
                                               : m_operation;
}

/**********************************************************/
bool TransformGizmo::manipulate(Operation operation, const View& view,
                                glm::mat4& matrix)
/**********************************************************/
{
  if (view.viewportSize.x <= 0.0f || view.viewportSize.y <= 0.0f)
  {
    return false;
  }

  m_visible = true;
  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist();
  ImGuizmo::SetRect(view.viewportMin.x, view.viewportMin.y, view.viewportSize.x,
                    view.viewportSize.y);
  const bool changed = ImGuizmo::Manipulate(
      glm::value_ptr(view.view), glm::value_ptr(view.proj),
      toImGuizmo(operation), m_worldSpace ? ImGuizmo::WORLD : ImGuizmo::LOCAL,
      glm::value_ptr(matrix));
  s_dragging = ImGuizmo::IsUsingAny();
  return changed;
}

/**********************************************************/
bool TransformGizmo::isHovered() const
/**********************************************************/
{
  return m_visible && ImGuizmo::IsOver();
}

/**********************************************************/
bool TransformGizmo::isDragging()
/**********************************************************/
{
  return s_dragging;
}

}  // namespace app
