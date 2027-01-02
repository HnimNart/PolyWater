#include "resolution_editor.hpp"

#include <imgui.h>

#include <algorithm>
#include <iterator>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "property_editor.hpp"

namespace
{

struct Preset
{
  const char* name;
  WindowSize size;
};

constexpr Preset kPresets[] = {
    {"720p (1280 x 720)", {1280, 720}},
    {"1080p (1920 x 1080)", {1920, 1080}},
    {"1440p (2560 x 1440)", {2560, 1440}},
    {"4K (3840 x 2160)", {3840, 2160}},
};
constexpr const char* kFitWindow = "Fit window";
constexpr int kMinSize = 16;
constexpr int kMaxSize = 7680;  // Width of 8K

}  // namespace

namespace app
{

/**********************************************************/
bool ResolutionEditor::render(std::optional<WindowSize>& resolution,
                              const WindowSize& current)
/**********************************************************/
{
  namespace PE = app;
  if (!PE::begin("ResolutionTable"))
  {
    return false;
  }

  const std::optional<WindowSize> previous = resolution;
  const char* preview = kFitWindow;
  if (resolution)
  {
    const auto* preset =
        std::ranges::find(kPresets, *resolution, &Preset::size);
    preview = preset != std::end(kPresets) ? preset->name : "Custom";
  }
  const auto presetCombo = [&]
  {
    if (!ImGui::BeginCombo("##preset", preview))
    {
      return false;
    }
    if (ImGui::Selectable(kFitWindow, !resolution))
    {
      resolution.reset();
    }
    for (const Preset& preset : kPresets)
    {
      if (ImGui::Selectable(preset.name, resolution == preset.size))
      {
        resolution = preset.size;
      }
    }
    ImGui::EndCombo();
    return false;
  };
  PE::entry("Resolution", presetCombo);

  // Only used when done typing, because each new size allocates all images
  if (!m_typing)
  {
    m_typed = {current.width, current.height};
  }
  const auto sizeInput = [&]
  {
    ImGui::InputInt2("##size", glm::value_ptr(m_typed));
    m_typing = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
      const glm::uvec2 size(glm::clamp(m_typed, kMinSize, kMaxSize));
      resolution = WindowSize{size.x, size.y};
    }
    return false;
  };
  PE::entry("Width, Height", sizeInput, "Type any size in pixels");

  PE::end();
  return resolution != previous;
}

}  // namespace app
