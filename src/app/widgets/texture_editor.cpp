#include "texture_editor.hpp"

#include <imgui.h>

#include <algorithm>
#include <string>

#include "asset_widgets.hpp"
#include "core/string_utils.hpp"
#include "tooltip.hpp"

namespace app
{

/**********************************************************/
bool textureWidget(const scene::SceneResourcesManager& resources,
                   const core::Image& image, IDeviceAssets& deviceResources)
/**********************************************************/
{
  // --- HEADER INFO ---
  std::string fileName = core::getFileName(image.filename);
  ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Source: %s",
                     fileName.c_str());
  app::tooltip(image.filename.c_str(), true, 0.5f);
  ImGui::Dummy(ImVec2(0.0f, 2.0f));

  // --- OUTER LAYOUT TABLE ---
  bool remove = false;
  if (ImGui::BeginTable("##ImageAndMeta", 2, ImGuiTableFlags_SizingStretchProp))
  {
    ImGui::TableNextRow();

    // --- LEFT COLUMN: IMAGE PREVIEW ---
    ImGui::TableNextColumn();
    ImTextureID gpuHandle = deviceResources.getTextureHandle(image.textureId);
    if (gpuHandle)
    {
      float availWidth = ImGui::GetContentRegionAvail().x;
      float ratio =
          (image.width > 0) ? (float) image.height / (float) image.width : 1.0f;
      float displayWidth = std::min(availWidth * 0.9f, 200.0f);
      ImGui::Image(gpuHandle, ImVec2(displayWidth, displayWidth * ratio),
                   ImVec2(0, 0), ImVec2(1, 1), ImVec4(1, 1, 1, 1),
                   ImVec4(1, 1, 1, 0.3f));
    }
    else
    {
      ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "Invalid GPU State");
    }

    // --- RIGHT COLUMN: METADATA ---
    ImGui::TableNextColumn();
    if (ImGui::BeginTable("##TexSpecs", 2, ImGuiTableFlags_SizingFixedFit))
    {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextDisabled("Resolution:");
      ImGui::TableNextColumn();
      ImGui::Text("%u x %u", image.width, image.height);

      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextDisabled("Format:");
      ImGui::TableNextColumn();
      ImGui::Text("%s", core::formatToString(image.format));

      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextDisabled("ID:");
      ImGui::TableNextColumn();
      ImGui::Text("%ld", image.textureId);
      ImGui::EndTable();
    }
    remove = deleteTextureButton(resources, image.textureId);
    ImGui::EndTable();
  }
  return remove;
}

}  // namespace app
