#pragma once

#include <imgui/imgui.h>

#include <glm/glm.hpp>

#include "shaders/shared/structs.h"

namespace app
{

// Draws 2D screen-space gizmos for all punctual lights over the Viewport image.
void drawLights(const shaderio::SceneInfo& sceneInfo, const glm::mat4& viewProj,
                ImVec2 viewportMin, ImVec2 viewportSize);

}  // namespace app
