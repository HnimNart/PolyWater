#pragma once

#include <imgui.h>

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "property_editor.hpp"
#include "scene/resources/scene_resources.hpp"

// Pieces that the Scene and Inspector windows share

namespace app
{

// Finds the name of an asset or instance, or nullptr if it has none.
const std::string*
findName(const std::unordered_map<std::string, uint32_t>& names, uint32_t id);

// All names by ID, or nullptr where an ID has none.
std::vector<const std::string*>
namesById(const std::unordered_map<std::string, uint32_t>& names);

// Search field above a list of names. Ignores case.
class NameFilter
{
public:
  void render(const char* hint);
  [[nodiscard]] bool passes(const std::string& name) const;

private:
  char m_text[128] = {};
};

/**
 * @brief One selectable row for each pair of name and ID.
 * @return true if another ID was chosen.
 */
template <typename Items, typename Id>
bool nameItems(const Items& items, Id& current);

/**
 * @brief Row with a dropdown list. Call inside a property table.
 * @param getItems Returns pairs of name and ID. Only called while it is open.
 * @param goTo Optional, called by an arrow button behind the list.
 * @return true if another ID was chosen.
 */
template <typename Id, typename GetItems>
bool nameCombo(const char* label, const std::string& preview, Id& current,
               const GetItems& getItems,
               const std::function<void()>& goTo = {});

/**
 * @brief Button that asks before it deletes, unless the question is empty.
 * @return true if it should be deleted now.
 */
bool deleteButton(const char* label, const std::string& question = {});

// Name the instances or materials that are affected, if there are any.
bool deleteMeshButton(const scene::SceneResourcesManager& resources, MeshID id);
bool deleteTextureButton(const scene::SceneResourcesManager& resources,
                         TextureID id);

// ---------------------------------------------------------------------------
// Implementation
// ---------------------------------------------------------------------------
/**********************************************************/
template <typename Items, typename Id>
bool nameItems(const Items& items, Id& current)
/**********************************************************/
{
  bool changed = false;
  int row = 0;
  for (const auto& [name, id] : items)
  {
    const bool selected = id == current;
    ImGui::PushID(row++);
    if (ImGui::Selectable(name.c_str(), selected) && !selected)
    {
      current = id;
      changed = true;
    }
    if (selected)
    {
      ImGui::SetItemDefaultFocus();
    }
    ImGui::PopID();
  }
  return changed;
}

/**********************************************************/
template <typename Id, typename GetItems>
bool nameCombo(const char* label, const std::string& preview, Id& current,
               const GetItems& getItems, const std::function<void()>& goTo)
/**********************************************************/
{
  const auto combo = [&]
  {
    if (goTo)
    {
      const float arrowWidth =
          ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
      ImGui::SetNextItemWidth(-arrowWidth);
    }
    bool changed = false;
    if (ImGui::BeginCombo("##hidden", preview.c_str(),
                          ImGuiComboFlags_HeightLargest))
    {
      changed = nameItems(getItems(), current);
      ImGui::EndCombo();
    }
    if (goTo)
    {
      ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
      if (ImGui::ArrowButton("Go to", ImGuiDir_Right))
      {
        goTo();
      }
      ImGui::SetItemTooltip("Show in the Inspector");
    }
    return changed;
  };
  return app::entry(label, combo);
}

}  // namespace app
