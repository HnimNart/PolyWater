#pragma once

#include <imgui/imgui.h>

#include <memory>
#include <span>

#include "scene/resources/scene_resources.hpp"
#include "sky.hpp"
#include "transform_fields.hpp"

class IDeviceAssets;
namespace core
{
class CameraManipulator;
}

namespace app
{

/**
 * @brief All rows of one punctual light. Call inside a property table.
 * @return true if the light changed.
 */
bool lightFields(shaderio::PunctualLight& light, CachedField& direction);

[[nodiscard]] const char* lightTypeName(shaderio::LightType type);

// Adds a point light. Only call it if there are less than MAX_LIGHTS.
void addLight(scene::SceneResourcesManager& resources);

class LightEditor
{
public:
  // The environment and the settings for all lights
  void render(scene::SceneResourcesManager& resources,
              const std::shared_ptr<IDeviceAssets>& deviceResources);

  // Draws the light markers, if enabled. Ctrl+L toggles them. Call inside the
  // viewport window.
  void renderGizmos(std::span<const shaderio::PunctualLight> lights,
                    const core::CameraManipulator& camera, ImVec2 viewportMin,
                    ImVec2 viewportSize);

  bool showGizmos() const { return m_showGizmos; }

private:
  SkyEditor m_skyEditor;
  bool m_showGizmos = true;
};

}  // namespace app
