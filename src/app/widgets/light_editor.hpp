#pragma once

#include <imgui/imgui.h>

#include <array>
#include <memory>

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

// Removes a light. The lights after it move down by one index.
void removeLight(shaderio::PunctualLights& lights, int index);

class LightEditor
{
public:
  scene::LightChangedBitMask render(scene::SceneResourcesManager&             resources,
                             const std::shared_ptr<IDeviceAssets>& deviceResources);

  // Draws the light markers, if enabled. Ctrl+L toggles them. Call inside the
  // viewport window.
  void renderGizmos(const shaderio::SceneInfo& sceneInfo,
                    const core::CameraManipulator& camera, ImVec2 viewportMin,
                    ImVec2 viewportSize);

  bool showGizmos() const { return m_showGizmos; }

private:
  SkyEditor m_skyEditor;
  bool m_showGizmos = true;
  std::array<CachedField, MAX_LIGHTS> m_directions{};
};

}  // namespace app
