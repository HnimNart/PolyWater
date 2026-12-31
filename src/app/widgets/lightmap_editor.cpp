#include "lightmap_editor.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace
{
/**********************************************************/
template <typename Map>
std::string lightmapPreviewName(const Map& names, uint32_t id,
                                const char* fallback)
/**********************************************************/
{
  for (const auto& [name, value] : names)
    if (value == id)
      return name;
  return fmt::format("{} {}", fallback, id);
}
}  // namespace

namespace app
{

/**********************************************************/
void LightmapEditor::reset()
/**********************************************************/
{
  m_showLightmapUvs = false;
  m_focusLightmapUvs = false;
  m_showLightmapTexelGrid = false;
  m_texelGridError.clear();
  m_uvPreviewMesh.reset();
  m_uvPreviewInstance.reset();
}

/**********************************************************/
bool LightmapEditor::texelGridActive(scene::LightmapController& lightmaps)
/**********************************************************/
{
  return m_showLightmapTexelGrid && lightmaps.uvsCurrent();
}

/**********************************************************/
void LightmapEditor::failTexelGrid(const std::string& error)
/**********************************************************/
{
  m_showLightmapTexelGrid = false;
  m_texelGridError = "Lightmap texel preview failed: " + error;
}

/**********************************************************/
bool LightmapEditor::render(scene::LightmapController& lightmaps,
                            shaderio::RasterParams& rasterParams,
                            glm::vec4& previewColor)
/**********************************************************/
{
  bool changed = false;
  if (ImGui::CollapsingHeader("Indirect lightmaps"))
  {
    bool indirectEnabled = rasterParams.bakedIndirectEnabled != 0;
    if (ImGui::Checkbox("Enable baked indirect lighting", &indirectEnabled))
    {
      rasterParams.bakedIndirectEnabled = indirectEnabled ? 1 : 0;
      changed = true;
    }
    if (lightmaps.bakeStale())
    {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.7f, 0.2f, 1.0f));
      ImGui::TextWrapped(
          "Scene or bake settings changed: baked lighting is out of date; "
          "rebake to update.");
      ImGui::PopStyleColor();
    }
    auto& settings = lightmaps.settings();
    const auto* preparedUvs = lightmaps.preparedUvs();
    ImGui::BeginDisabled(lightmaps.active());

    ImGui::SliderInt("Resolution", &settings.resolution, 16, 1024);
    if (ImGui::Button("Generate lightmap UVs"))
      lightmaps.requestUvs();

    ImGui::BeginDisabled(!preparedUvs || preparedUvs->meshes.empty());
    if (ImGui::Button("View UV maps"))
    {
      m_showLightmapUvs = true;
      m_focusLightmapUvs = true;
    }
    if (ImGui::Checkbox("Overlay lightmap texels", &m_showLightmapTexelGrid))
    {
      m_texelGridError.clear();
      changed = true;
    }
    if (m_showLightmapTexelGrid &&
        ImGui::ColorEdit4("Texel grid color", &previewColor.x))
    {
      changed = true;
    }

    ImGui::EndDisabled();

    ImGui::SliderInt("Bake samples", &settings.samples, 1, (1 << 16));
    ImGui::SliderInt("Bake bounces", &settings.bounces, 1, 16);
    ImGui::Checkbox("Use MIS for lightmap bake", &settings.misEnabled);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Use multiple importance sampling for indirect lightmap bounces.");
    if (ImGui::InputInt("Bake rows per step", &settings.rowsPerStep))
      settings.rowsPerStep = std::clamp(settings.rowsPerStep, 1, 8192);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Lightmap rows processed per step (1-8192).");
    ImGui::SliderFloat("Maximum irradiance", &settings.maxIrradiance, 0.0f,
                       100.0f, "%.1f");
    ImGui::Checkbox("Denoise baked indirect lighting", &settings.denoise);
    ImGui::BeginDisabled(!settings.denoise);
    ImGui::SliderFloat("Denoise strength", &settings.denoiseStrength, 0.0f,
                       1.0f, "%.2f");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!preparedUvs ||
                         preparedUvs->resolution != settings.resolution);
    if (ImGui::Button("Bake indirect lighting"))
      lightmaps.requestBake();
    ImGui::EndDisabled();

    ImGui::EndDisabled();
    if (m_showLightmapTexelGrid && !lightmaps.uvsCurrent())
      ImGui::TextWrapped(
          "Scene geometry or receivers changed; generate UVs again.");
    if (m_showLightmapTexelGrid)
      ImGui::TextWrapped("Texel grid in Raster and Meshlet modes; zoom in to "
                         "resolve individual texels.");
    if (!m_texelGridError.empty())
      ImGui::TextWrapped("%s", m_texelGridError.c_str());
    if (const auto progress = lightmaps.progress())
    {
      ImGui::TextUnformatted("UV generation");
      ImGui::ProgressBar(progress->uvs);
      ImGui::TextUnformatted("Indirect lighting");
      ImGui::ProgressBar(progress->bake);
    }
    if (lightmaps.active() && ImGui::Button("Cancel"))
      lightmaps.cancel();
    if (!lightmaps.status().empty())
      ImGui::TextWrapped("%s", lightmaps.status().c_str());
    if (const auto timing = lightmaps.bakeTiming())
    {
      ImGui::Text("Bake elapsed: %.2f s%s", timing->elapsedSeconds,
                  timing->running ? " (running)" : "");
      if (timing->steps)
        ImGui::Text(
            "Backend: %.2f s; last step: %.1f ms; avg: %.1f ms (%zu steps)",
            timing->backendSeconds, timing->lastStepSeconds * 1000.0,
            timing->backendSeconds * 1000.0 / timing->steps, timing->steps);
    }
    ImGui::TextWrapped(
        "Diffuse and glTF PBR receivers only; other materials remain unbaked.");
  }
  return changed;
}

/**********************************************************/
void LightmapEditor::renderWindow(scene::LightmapController& lightmaps,
                                  scene::SceneResourcesManager& resources,
                                  IDeviceAssets& deviceResources)
/**********************************************************/
{
  if (!m_showLightmapUvs)
    return;

  ImGui::SetNextWindowSize(ImVec2(720, 740), ImGuiCond_FirstUseEver);
  if (m_focusLightmapUvs)
  {
    constexpr const char* windowName = "Lightmap UV maps";
    const ImGuiWindow* window = ImGui::FindWindowByName(windowName);
    const ImGuiWindowSettings* settings =
        ImGui::FindWindowSettingsByID(ImHashStr(windowName));
    const ImGuiID dockId = window     ? window->DockId
                           : settings ? settings->DockId
                                      : 0;
    const ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockId);
    // A saved tabless dock can hide the preview with no way to select it.
    if (node && node->IsNoTabBar())
    {
      const ImGuiViewport* viewport = ImGui::GetMainViewport();
      ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
      ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Always,
                              ImVec2(0.5f, 0.5f));
      ImGui::SetNextWindowSize(ImVec2(std::min(720.0f, viewport->WorkSize.x),
                                      std::min(740.0f, viewport->WorkSize.y)),
                               ImGuiCond_Always);
    }
    ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowCollapsed(false);
    m_focusLightmapUvs = false;
  }
  if (ImGui::Begin("Lightmap UV maps", &m_showLightmapUvs))
  {
    const auto* preparedUvs = lightmaps.preparedUvs();
    if (!preparedUvs || preparedUvs->meshes.empty())
      ImGui::TextUnformatted("Generate lightmap UVs to view the atlas.");
    else if (!lightmaps.uvsCurrent())
      ImGui::TextWrapped(
          "Scene geometry or receivers changed; generate UVs again.");
    else
    {
      const auto& meshes = preparedUvs->meshes;
      auto selected =
          m_uvPreviewMesh ? meshes.find(*m_uvPreviewMesh) : meshes.end();
      if (selected == meshes.end())
      {
        selected = meshes.begin();
        m_uvPreviewMesh = selected->first;
      }
      const auto label =
          lightmapPreviewName(resources.meshMap(), selected->first, "Mesh");
      if (ImGui::BeginCombo("Mesh", label.c_str()))
      {
        for (const auto& [id, mesh] : meshes)
        {
          const auto name =
              lightmapPreviewName(resources.meshMap(), id, "Mesh");
          ImGui::PushID(static_cast<int>(id));
          if (ImGui::Selectable(name.c_str(), id == selected->first))
            m_uvPreviewMesh = id;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      selected = meshes.find(*m_uvPreviewMesh);
      const auto& uv = selected->second.uv;
      if (ImGui::RadioButton("UV charts", !m_uvPreviewIrradiance))
        m_uvPreviewIrradiance = false;
      ImGui::SameLine();
      if (ImGui::RadioButton("Irradiance", m_uvPreviewIrradiance))
        m_uvPreviewIrradiance = true;

      ImTextureID irradianceTexture = 0;
      if (m_uvPreviewIrradiance)
      {
        const auto& instances = resources.data().instances;
        const auto matchesMesh = [&](size_t i)
        {
          return i < instances.size() &&
                 instances[i].meshIndex == selected->first &&
                 (instances[i].hit_group == MaterialType::eDiffuse ||
                  instances[i].hit_group == MaterialType::eGltfPbr);
        };
        if (!m_uvPreviewInstance || !matchesMesh(*m_uvPreviewInstance))
        {
          m_uvPreviewInstance.reset();
          for (size_t i = 0; i < instances.size(); ++i)
            if (matchesMesh(i))
            {
              m_uvPreviewInstance = static_cast<InstanceID>(i);
              break;
            }
        }
        if (m_uvPreviewInstance)
        {
          const auto name = lightmapPreviewName(
              resources.instanceMap(), *m_uvPreviewInstance, "Instance");
          if (ImGui::BeginCombo("Instance", name.c_str()))
          {
            for (size_t i = 0; i < instances.size(); ++i)
            {
              if (!matchesMesh(i))
                continue;
              const auto id = static_cast<InstanceID>(i);
              const auto instanceName =
                  lightmapPreviewName(resources.instanceMap(), id, "Instance");
              ImGui::PushID(static_cast<int>(id));
              if (ImGui::Selectable(instanceName.c_str(),
                                    id == *m_uvPreviewInstance))
                m_uvPreviewInstance = id;
              ImGui::PopID();
            }
            ImGui::EndCombo();
          }
          const auto texture =
              instances[*m_uvPreviewInstance].lightmapTextureIndex;
          if (!lightmaps.bakedUvsCurrent())
            ImGui::TextWrapped(
                "No matching baked irradiance; bake these UVs first.");
          else if (texture == 0)
            ImGui::TextWrapped("This instance has no baked irradiance.");
          else
          {
            irradianceTexture = deviceResources.getTextureHandle(texture);
            if (!irradianceTexture)
              ImGui::TextWrapped(
                  "Unable to display the baked irradiance texture.");
            if (lightmaps.bakeStale())
              ImGui::TextWrapped("Baked irradiance is out of date.");
          }
        }
        else
          ImGui::TextWrapped("This mesh has no lightmap receiver instances.");
        ImGui::SetNextItemWidth(160);
        ImGui::SliderFloat("Exposure (EV)", &m_uvPreviewExposure, -6.0f, 0.0f,
                           "%.1f");
        ImGui::TextWrapped("Linear HDR preview; values above 1 are clipped. "
                           "Lower exposure to see brighter irradiance.");
      }
      else
        ImGui::TextUnformatted("Colors represent UV charts.");
      ImGui::Text("%u x %u texels, %zu triangles", uv.width, uv.height,
                  uv.indices.size() / 3);
      ImGui::Checkbox("Triangle edges", &m_uvPreviewEdges);
      ImGui::SameLine();
      ImGui::SetNextItemWidth(160);
      ImGui::SliderFloat("Zoom", &m_uvPreviewZoom, 1.0f, 8.0f, "%.1fx");
      if (ImGui::BeginChild("UV atlas", ImVec2(0, 0), ImGuiChildFlags_Borders,
                            ImGuiWindowFlags_HorizontalScrollbar))
      {
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const float scale = std::max(0.01f, std::min(available.x / uv.width,
                                                     available.y / uv.height)) *
                            m_uvPreviewZoom;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size(float(uv.width) * scale, float(uv.height) * scale);
        ImGui::Dummy(size);
        auto* draw = ImGui::GetWindowDrawList();
        const auto oldFlags = draw->Flags;
        draw->Flags &= ~(ImDrawListFlags_AntiAliasedFill |
                         ImDrawListFlags_AntiAliasedLines);
        draw->AddRectFilled(origin,
                            ImVec2(origin.x + size.x, origin.y + size.y),
                            IM_COL32(24, 24, 28, 255));
        if (irradianceTexture)
        {
          const float exposure = std::exp2(m_uvPreviewExposure);
          draw->AddImage(irradianceTexture, origin,
                         ImVec2(origin.x + size.x, origin.y + size.y),
                         ImVec2(0, 0), ImVec2(1, 1),
                         ImGui::ColorConvertFloat4ToU32(
                             ImVec4(exposure, exposure, exposure, 1)));
        }
        const ImVec2 clipMin = draw->GetClipRectMin();
        const ImVec2 clipMax = draw->GetClipRectMax();
        for (int pass = m_uvPreviewIrradiance ? 1 : 0;
             pass < (m_uvPreviewEdges ? 2 : 1); ++pass)
        {
          for (size_t i = 0; i < uv.indices.size(); i += 3)
          {
            const auto& a = uv.vertices[uv.indices[i]];
            const auto& b = uv.vertices[uv.indices[i + 1]];
            const auto& c = uv.vertices[uv.indices[i + 2]];
            const ImVec2 p0(origin.x + a.uv.x * size.x,
                            origin.y + a.uv.y * size.y);
            const ImVec2 p1(origin.x + b.uv.x * size.x,
                            origin.y + b.uv.y * size.y);
            const ImVec2 p2(origin.x + c.uv.x * size.x,
                            origin.y + c.uv.y * size.y);
            if (std::max({p0.x, p1.x, p2.x}) < clipMin.x ||
                std::min({p0.x, p1.x, p2.x}) > clipMax.x ||
                std::max({p0.y, p1.y, p2.y}) < clipMin.y ||
                std::min({p0.y, p1.y, p2.y}) > clipMax.y)
              continue;
            if (pass == 0)
            {
              const uint32_t hash = a.chart * 2654435761u;
              float r, g, bColor;
              ImGui::ColorConvertHSVtoRGB(float(hash % 360) / 360.0f, 0.58f,
                                          0.88f, r, g, bColor);
              draw->AddTriangleFilled(
                  p0, p1, p2,
                  ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, bColor, 1)));
            }
            else
              draw->AddTriangle(p0, p1, p2, IM_COL32(15, 15, 18, 220));
          }
        }
        draw->Flags = oldFlags;
      }
      ImGui::EndChild();
    }
  }
  ImGui::End();
}

}  // namespace app
