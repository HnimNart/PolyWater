#include "light_gizmo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace app
{

namespace
{
bool projectToScreen(const glm::vec3& worldPos, const glm::mat4& viewProj,
                     ImVec2 viewportMin, ImVec2 viewportSize, ImVec2& outScreen)
{
  glm::vec4 clip = viewProj * glm::vec4(worldPos, 1.0f);
  if (clip.w <= 1e-4f)
    return false;

  glm::vec3 ndc = glm::vec3(clip) / clip.w;
  if (ndc.z < 0.0f || ndc.z > 1.0f)
    return false;

  outScreen.x = viewportMin.x + (ndc.x * 0.5f + 0.5f) * viewportSize.x;
  outScreen.y = viewportMin.y + (ndc.y * 0.5f + 0.5f) * viewportSize.y;
  return true;
}

/**********************************************************/
float markerScale(const shaderio::PunctualLight& light)
/**********************************************************/
{
  return std::clamp(
      0.6f + 0.35f * std::log10(1.0f + std::max(0.0f, light.intensity)), 0.6f,
      2.2f);
}

/**********************************************************/
float markerOuterRadius(const shaderio::PunctualLight& light)
/**********************************************************/
{
  return 11.0f * markerScale(light);
}
}  // namespace

/**********************************************************/
void drawLights(const shaderio::SceneInfo& sceneInfo, const glm::mat4& viewProj,
                ImVec2 viewportMin, ImVec2 viewportSize)
/**********************************************************/
{
  if (viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
    return;

  ImDrawList* drawList = ImGui::GetWindowDrawList();
  float dpiScale = ImGui::GetWindowDpiScale();
  ImVec2 mousePos = ImGui::GetMousePos();

  ImVec2 viewportMax(viewportMin.x + viewportSize.x,
                     viewportMin.y + viewportSize.y);
  drawList->PushClipRect(viewportMin, viewportMax, true);

  int lightCount = std::clamp(sceneInfo.light.punctual.numLights, 0, MAX_LIGHTS);
  for (int i = 0; i < lightCount; ++i)
  {
    const auto& light = sceneInfo.light.punctual.lights[i];
    if (light.type == shaderio::LightType::eDirectional)
      continue;

    ImVec2 center;
    if (!projectToScreen(light.position, viewProj, viewportMin, viewportSize,
                         center))
    {
      continue;
    }

    // Normalize bright HDR colors for display while preserving hue
    float maxComp =
        std::max({light.color.x, light.color.y, light.color.z, 1e-4f});
    glm::vec3 dispCol =
        (maxComp > 1.0f) ? (light.color / maxComp) : light.color;

    ImU32 fillCol = ImGui::ColorConvertFloat4ToU32(
        ImVec4(dispCol.x, dispCol.y, dispCol.z, 0.9f));
    ImU32 ringCol = ImGui::ColorConvertFloat4ToU32(
        ImVec4(dispCol.x, dispCol.y, dispCol.z, 0.35f));
    ImU32 borderCol = IM_COL32(255, 255, 255, 220);

    float intensityScale = markerScale(light);
    float radius = 6.0f * intensityScale * dpiScale;
    float outerRadius = markerOuterRadius(light) * dpiScale;

    drawList->AddCircle(center, outerRadius, ringCol, 16, 1.5f * dpiScale);
    drawList->AddCircleFilled(center, radius, fillCol, 16);
    drawList->AddCircle(center, radius, borderCol, 16, 1.2f * dpiScale);

    // Draw direction indicator and cone for spot lights
    if (light.type == shaderio::LightType::eSpot)
    {
      glm::vec3 dir = glm::length(light.direction) > 1e-4f
                          ? glm::normalize(light.direction)
                          : glm::vec3(0.0f, -1.0f, 0.0f);
      float coneLen = 2.0f * intensityScale;
      ImVec2 tip;
      if (projectToScreen(light.position + dir * coneLen, viewProj, viewportMin,
                          viewportSize, tip))
      {
        drawList->AddLine(center, tip, borderCol, 1.5f * dpiScale);
      }

      // Build orthonormal basis around dir for the cone base circle
      glm::vec3 up = (std::abs(dir.y) < 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f)
                                               : glm::vec3(1.0f, 0.0f, 0.0f);
      glm::vec3 tangent = glm::normalize(glm::cross(up, dir));
      glm::vec3 bitangent = glm::cross(dir, tangent);

      float coneAngle = std::clamp(light.coneAngle, 0.01f, 1.55f);
      float coneRadius = coneLen * std::tan(coneAngle);
      glm::vec3 ringCenter = light.position + dir * coneLen;

      constexpr int kSegments = 24;
      ImVec2 prevPt;
      bool prevValid = false;
      ImVec2 firstPt;
      bool firstValid = false;

      for (int s = 0; s <= kSegments; ++s)
      {
        float a = (static_cast<float>(s % kSegments) / kSegments) * 6.2831853f;
        glm::vec3 worldPt =
            ringCenter +
            (tangent * std::cos(a) + bitangent * std::sin(a)) * coneRadius;

        ImVec2 pt;
        bool valid =
            projectToScreen(worldPt, viewProj, viewportMin, viewportSize, pt);

        if (s == 0)
        {
          firstPt = pt;
          firstValid = valid;
        }
        if (valid && prevValid)
        {
          drawList->AddLine(prevPt, pt, fillCol, 1.2f * dpiScale);
        }
        if (valid && s < kSegments && (s % (kSegments / 4) == 0))
        {
          drawList->AddLine(center, pt, ringCol, 1.2f * dpiScale);
        }

        prevPt = pt;
        prevValid = valid;
      }
      if (firstValid && prevValid)
      {
        drawList->AddLine(prevPt, firstPt, fillCol, 1.2f * dpiScale);
      }
    }

    // Label index next to the gizmo
    char label[16];
    std::snprintf(label, sizeof(label), "%d", i);
    drawList->AddText(ImVec2(center.x + outerRadius + 2.0f * dpiScale,
                             center.y - radius),
                      IM_COL32(255, 255, 255, 220), label);

    // Hover tooltip
    float dx = mousePos.x - center.x;
    float dy = mousePos.y - center.y;
    if ((dx * dx + dy * dy) <= (outerRadius * outerRadius))
    {
      if (light.type == shaderio::LightType::eSpot)
      {
        ImGui::SetTooltip(
            "Light %d (Spot)\nIntensity: %.2f\nCone Angle: %.1f deg\n"
            "Pos: (%.2f, %.2f, %.2f)",
            i, light.intensity, glm::degrees(light.coneAngle), light.position.x,
            light.position.y, light.position.z);
      }
      else
      {
        ImGui::SetTooltip(
            "Light %d (Point)\nIntensity: %.2f\nPos: (%.2f, %.2f, %.2f)", i,
            light.intensity, light.position.x, light.position.y,
            light.position.z);
      }
    }
  }

  drawList->PopClipRect();
}

/**********************************************************/
std::optional<uint32_t> pickLight(const shaderio::SceneInfo& sceneInfo,
                                  const glm::mat4& viewProj, ImVec2 viewportMin,
                                  ImVec2 viewportSize, ImVec2 mousePos,
                                  float dpiScale)
/**********************************************************/
{
  std::optional<uint32_t> picked;
  float pickedDepth = 0.0f;
  const int lightCount =
      std::clamp(sceneInfo.light.punctual.numLights, 0, MAX_LIGHTS);
  for (int i = 0; i < lightCount; ++i)
  {
    const auto& light = sceneInfo.light.punctual.lights[i];
    ImVec2 center;
    if (light.type == shaderio::LightType::eDirectional ||
        !projectToScreen(light.position, viewProj, viewportMin, viewportSize,
                         center))
    {
      continue;
    }

    const float dx = mousePos.x - center.x;
    const float dy = mousePos.y - center.y;
    const float radius = markerOuterRadius(light) * dpiScale;
    const float depth = (viewProj * glm::vec4(light.position, 1.0f)).w;
    if (dx * dx + dy * dy <= radius * radius &&
        (!picked || depth < pickedDepth))
    {
      picked = static_cast<uint32_t>(i);
      pickedDepth = depth;
    }
  }
  return picked;
}

}  // namespace app
