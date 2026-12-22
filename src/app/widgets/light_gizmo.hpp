#pragma once

#include <imgui/imgui.h>

#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "shaders/shared/structs.h"

namespace app
{

// Draws 2D screen-space gizmos for all punctual lights over the Viewport image.
void drawLights(const shaderio::SceneInfo& sceneInfo, const glm::mat4& viewProj,
                ImVec2 viewportMin, ImVec2 viewportSize);

/**
 * @brief Finds the light whose marker is under the mouse.
 * @return Index of the light closest to the camera, or nullopt if none is hit.
 */
std::optional<uint32_t> pickLight(const shaderio::SceneInfo& sceneInfo,
                                  const glm::mat4& viewProj, ImVec2 viewportMin,
                                  ImVec2 viewportSize, ImVec2 mousePos,
                                  float dpiScale);

}  // namespace app
