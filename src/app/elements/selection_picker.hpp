#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

#include <glm/glm.hpp>

#include "app/app_element_interface.hpp"
#include "core/math.hpp"
#include "scene/resources/scene_resources.hpp"
#include "scene/scene_picker.hpp"

// Forward Declarations
namespace core
{
class CameraManipulator;
}

namespace app
{

// Object currently selected in the viewport.
struct Selection
{
  enum class Type : uint8_t
  {
    eNone,
    eInstance,
    ePunctualLight
  };

  Type type = Type::eNone;
  uint32_t index = 0;
};

// Finds the instance or light under the mouse when the viewport is clicked.
class SelectionPickerElement final : public IAppElement
{
public:
  using SelectionCallback = std::function<void(const Selection&)>;

  SelectionPickerElement(const scene::SceneResourcesManager& sceneResources,
                         std::shared_ptr<core::CameraManipulator> camera);

  void onSceneUpdate(const scene::SceneResourcesManager& sceneResources);

  void onAttach(Application* app) override;
  void onUIRender() override;

  // Set the function to call when the viewport is clicked. The selection is
  // empty if nothing was hit.
  void setSelectionCallback(SelectionCallback callback)
  {
    m_onSelect = std::move(callback);
  }

  // Lights are only picked while their markers are drawn
  void setLightsPickable(bool pickable) { m_lightsPickable = pickable; }

  // Set while the mouse is on something that takes the click first
  void setBlocked(bool blocked) { m_blocked = blocked; }

  std::optional<InstanceID> pickInstance(glm::vec2 mousePos);

private:
  core::Ray getRayFromMouse(float mouseX, float mouseY, float width,
                            float height);
  std::optional<scene::RayHit> intersect(glm::vec2 mousePos, core::Ray& ray);
  std::optional<glm::vec3> pickPosition(glm::vec2 mousePos);
  Selection pick(glm::vec2 mousePos);

  // References
  const scene::SceneResourcesManager& m_sceneResources;
  std::shared_ptr<core::CameraManipulator> m_camera;
  scene::InstanceAccelerator m_accel;

  SelectionCallback m_onSelect{};
  bool m_lightsPickable = true;
  bool m_blocked = false;
  bool m_clickPending = false;
};

}  // namespace app
