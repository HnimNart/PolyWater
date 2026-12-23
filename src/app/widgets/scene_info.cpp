#include "scene_info.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <cstdint>
#include <string>

#include "property_editor.hpp"
#include "scene/scene_stats.hpp"
#include "tooltip.hpp"

namespace
{

/**********************************************************/
std::string formatCount(uint64_t count)
/**********************************************************/
{
  std::string text = std::to_string(count);
  for (int i = static_cast<int>(text.size()) - 3; i > 0; i -= 3)
  {
    text.insert(static_cast<size_t>(i), ",");
  }
  return text;
}

/**********************************************************/
std::string formatBytes(size_t bytes)
/**********************************************************/
{
  constexpr double kKiB = 1024.0;
  const double size = static_cast<double>(bytes);
  if (size < kKiB * kKiB)
  {
    return fmt::format("{:.1f} KiB", size / kKiB);
  }
  if (size < kKiB * kKiB * kKiB)
  {
    return fmt::format("{:.1f} MiB", size / (kKiB * kKiB));
  }
  return fmt::format("{:.2f} GiB", size / (kKiB * kKiB * kKiB));
}

/**********************************************************/
std::string formatVector(const glm::vec3& v)
/**********************************************************/
{
  return fmt::format("{:.2f}, {:.2f}, {:.2f}", v.x, v.y, v.z);
}

/**********************************************************/
void geometryRow(const char* label, uint64_t loaded, uint64_t placed)
/**********************************************************/
{
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(label);
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(formatCount(placed).c_str());
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(formatCount(loaded).c_str());
}

/**********************************************************/
void geometryTable(const scene::SceneStats& stats)
/**********************************************************/
{
  if (!ImGui::BeginTable("Geometry", 3,
                         ImGuiTableFlags_BordersOuter |
                             ImGuiTableFlags_Resizable))
  {
    return;
  }
  ImGui::TableSetupColumn("");
  ImGui::TableSetupColumn("In scene");
  ImGui::TableSetupColumn("Loaded");
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  ImGui::TableNextColumn();
  ImGui::TableNextColumn();
  ImGui::TableHeader("In scene");
  app::tooltip("Counts a mesh once for each of its instances");
  ImGui::TableNextColumn();
  ImGui::TableHeader("Loaded");
  app::tooltip("Counts each mesh in memory once, also without an instance");

  geometryRow("Triangles", stats.loaded.triangles, stats.placed.triangles);
  geometryRow("Vertices", stats.loaded.vertices, stats.placed.vertices);
  geometryRow("Meshlets", stats.loaded.meshlets, stats.placed.meshlets);
  ImGui::EndTable();
}

/**********************************************************/
std::string environmentName(const scene::SceneResourcesManager& resources)
/**********************************************************/
{
  const shaderio::Light& light = resources.sceneInfo().light;
  if (light.useSky)
  {
    return "Sky";
  }
  if (light.useEnv)
  {
    return resources.envmapSourcePath().filename().string();
  }
  return "Solid color";
}

}  // namespace

namespace app
{

/**********************************************************/
void sceneInfoWidget(const scene::SceneResourcesManager& resources)
/**********************************************************/
{
  namespace PE = app;
  const scene::SceneStats stats = scene::computeSceneStats(resources);

  if (ImGui::CollapsingHeader("Geometry", ImGuiTreeNodeFlags_DefaultOpen))
  {
    geometryTable(stats);
  }

  if (ImGui::CollapsingHeader("Contents", ImGuiTreeNodeFlags_DefaultOpen) &&
      PE::begin("Contents"))
  {
    PE::entry("Instances", formatCount(stats.instances));
    PE::entry("Meshes",
              stats.unusedMeshes == 0
                  ? formatCount(stats.meshes)
                  : fmt::format("{} ({} unused)", formatCount(stats.meshes),
                                formatCount(stats.unusedMeshes)));
    PE::entry("Materials", formatCount(stats.materials));
    PE::entry("Textures", formatCount(stats.textures));
    PE::end();
  }

  if (ImGui::CollapsingHeader("Lighting", ImGuiTreeNodeFlags_DefaultOpen) &&
      PE::begin("Lighting"))
  {
    PE::entry("Environment", environmentName(resources));
    if (stats.envmapBytes > 0)
    {
      const core::Image& image = resources.getEnvmap();
      PE::entry("Environment Size",
                fmt::format("{} x {}", image.width, image.height));
    }
    PE::entry("Point Lights", formatCount(stats.pointLights));
    PE::entry("Spot Lights", formatCount(stats.spotLights));
    PE::entry("Directional Lights", formatCount(stats.directionalLights));
    PE::entry("Emissive Triangles", formatCount(stats.emissiveTriangles));
    PE::end();
  }

  if (ImGui::CollapsingHeader("Bounds", ImGuiTreeNodeFlags_DefaultOpen) &&
      PE::begin("Bounds"))
  {
    const shaderio::BoundingBox& bounds = stats.bounds;
    if (bounds.min.x > bounds.max.x)
    {
      PE::entry("Size", "Empty");
    }
    else
    {
      PE::entry("Size", formatVector(bounds.max - bounds.min));
      PE::entry("Min", formatVector(bounds.min));
      PE::entry("Max", formatVector(bounds.max));
    }
    PE::end();
  }

  if (ImGui::CollapsingHeader("Memory", ImGuiTreeNodeFlags_DefaultOpen) &&
      PE::begin("Memory"))
  {
    const auto textEntry =
        [](const char* label, const std::string& value, const char* tooltip)
    {
      PE::entry(
          label,
          [&value]
          {
            ImGui::TextUnformatted(value.c_str());
            return false;
          },
          tooltip);
    };
    textEntry("Meshes", formatBytes(stats.meshBytes),
              "Vertices, indices and meshlets, without the ray tracing "
              "acceleration structures");
    textEntry("Textures", formatBytes(stats.textureBytes),
              "Uncompressed pixels, without mipmaps and lightmaps");
    textEntry("Environment Map", formatBytes(stats.envmapBytes),
              "Uncompressed pixels, without mipmaps");
    PE::end();
  }
}

}  // namespace app
