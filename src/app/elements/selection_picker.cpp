#include "selection_picker.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <app/widgets/light_gizmo.hpp>
#include <app/widgets/window.hpp>
#include <core/logger.hpp>
#include <glm/gtc/matrix_inverse.hpp>

#include "core/camera.hpp"
#include "shaders/shared/structs.h"

/**********************************************************/
app::SelectionPickerElement::SelectionPickerElement(
    const scene::SceneResourcesManager& sceneResources,
    std::shared_ptr<core::CameraManipulator> camera) :
    m_sceneResources(sceneResources), m_camera(std::move(camera))
/**********************************************************/
{
}

/**********************************************************/
void app::SelectionPickerElement::onSceneUpdate(
    const scene::SceneResourcesManager& scene)
/**********************************************************/
{
  m_accel.sync(scene);
}

/**********************************************************/
void app::SelectionPickerElement::onAttach(Application*)
/**********************************************************/
{
  LOGI("Adding Selection Picker Element\n");
}

/**********************************************************/
void app::SelectionPickerElement::onUIRender()
/**********************************************************/
{
  const ImGuiIO& io = ImGui::GetIO();

  // Modifiers are left to the camera
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
  {
    m_clickPending = !m_blocked && !io.KeyCtrl && !io.KeyShift && !io.KeyAlt &&
                     app::isWindowHovered(ImGui::FindWindowByName("Viewport"));
  }

  // The camera orbits around and zooms to what is under the mouse
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || io.MouseWheel != 0.0F)
  {
    const ImVec2 mousePos = ImGui::GetMousePos();
    m_camera->setPivot(pickPosition(glm::vec2(mousePos.x, mousePos.y)));
  }

  if (!m_clickPending || !ImGui::IsMouseReleased(ImGuiMouseButton_Left))
  {
    return;
  }
  m_clickPending = false;

  // A drag orbits the camera, so only a click in place selects. ElementCamera
  // starts to move at the same distance.
  if (ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left))
  {
    return;
  }

  if (m_onSelect)
  {
    const ImVec2 mousePos = ImGui::GetMousePos();
    m_onSelect(pick(glm::vec2(mousePos.x, mousePos.y)));
  }
}

/**********************************************************/
app::Selection app::SelectionPickerElement::pick(glm::vec2 mousePos)
/**********************************************************/
{
  // Light markers are drawn on top of the scene, so they are hit first
  const ImGuiWindow* viewport = ImGui::FindWindowByName("Viewport");
  if (m_lightsPickable && viewport)
  {
    const ImRect image =
        app::viewportImageRect(*viewport, m_camera->getAspectRatio());
    const glm::mat4 viewProj =
        m_camera->getPerspectiveMatrix() * m_camera->getViewMatrix();
    const auto light = app::pickLight(m_sceneResources.getPunctualLights(),
                                      viewProj, image.Min, image.GetSize(),
                                      ImVec2(mousePos.x, mousePos.y),
                                      viewport->Viewport->DpiScale);
    if (light)
    {
      return {Selection::Type::ePunctualLight, *light};
    }
  }

  if (const auto instance = pickInstance(mousePos))
  {
    return {Selection::Type::eInstance, *instance};
  }
  return {};
}

/**********************************************************/
std::optional<scene::RayHit>
app::SelectionPickerElement::intersect(glm::vec2 mouseAbs, core::Ray& ray,
                                       bool checkHovered)
/**********************************************************/
{
  ImGuiWindow* viewport = ImGui::FindWindowByName("Viewport");
  if (!viewport || (checkHovered && !app::isWindowHovered(viewport)))
    return std::nullopt;  // Using nullopt instead of -1 for optional

  const ImRect image =
      app::viewportImageRect(*viewport, m_camera->getAspectRatio());
  if (!image.Contains(ImVec2(mouseAbs.x, mouseAbs.y)))
    return std::nullopt;

  float relX = mouseAbs.x - image.Min.x;
  float relY = mouseAbs.y - image.Min.y;

  // The scene may have changed since the last pick
  m_accel.sync(m_sceneResources);

  ray = getRayFromMouse(relX, relY, image.GetWidth(), image.GetHeight());
  return m_accel.intersect(ray.origin, ray.direction);
}

/**********************************************************/
std::optional<InstanceID>
app::SelectionPickerElement::pickInstance(glm::vec2 mouseAbs, bool checkHovered)
/**********************************************************/
{
  core::Ray ray;
  const auto hit = intersect(mouseAbs, ray, checkHovered);
  if (!hit)
  {
    return std::nullopt;
  }
  return hit->instanceID;
}

/**********************************************************/
std::optional<glm::vec3>
app::SelectionPickerElement::pickPosition(glm::vec2 mouseAbs)
/**********************************************************/
{
  core::Ray ray;
  const auto hit = intersect(mouseAbs, ray);
  if (!hit)
  {
    return std::nullopt;
  }
  return ray.origin + ray.direction * hit->t;
}

/**********************************************************/
// Ray Generation
/**********************************************************/
core::Ray app::SelectionPickerElement::getRayFromMouse(float mouseX,
                                                       float mouseY,
                                                       float width,
                                                       float height)
/**********************************************************/
{
  // NDC [-1, 1].
  float x = (2.0f * mouseX) / width - 1.0f;
  float y = (2.0f * mouseY) / height - 1.0f;

  glm::mat4 invProjView = glm::inverse(m_camera->getPerspectiveMatrix() *
                                       m_camera->getViewMatrix());

  // Near and far plane points in Vulkan [0, 1] NDC depth
  glm::vec4 rayStartNDC(x, y, 0.0f, 1.0f);
  glm::vec4 rayEndNDC(x, y, 1.0f, 1.0f);

  glm::vec4 worldStart = invProjView * rayStartNDC;
  worldStart /= worldStart.w;
  glm::vec4 worldEnd = invProjView * rayEndNDC;
  worldEnd /= worldEnd.w;

  glm::vec3 dir = glm::normalize(glm::vec3(worldEnd - worldStart));

  return core::Ray{m_camera->getEye(), dir};
}
