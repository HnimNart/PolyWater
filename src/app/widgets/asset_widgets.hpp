#pragma once

#include <imgui.h>

#include <string>
#include <unordered_map>

#include "property_editor.hpp"
#include "scene/resources/scene_resources.hpp"

// Pieces that the Scene tab and the Selection window share

namespace app
{

// Finds the name of an asset or instance, or nullptr if it has none.
const std::string*
findName(const std::unordered_map<std::string, uint32_t>& names, uint32_t id);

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
 * @return true if another ID was chosen.
 */
template <typename Id, typename GetItems>
bool nameCombo(const char* label, const std::string& preview, Id& current,
               const GetItems& getItems);

// The same for assets, in alphabetical order.
bool nameCombo(const char* label,
               const std::unordered_map<std::string, uint32_t>& names,
               uint32_t& current);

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
               const GetItems& getItems)
/**********************************************************/
{
  const auto combo = [&]
  {
    if (!ImGui::BeginCombo("##hidden", preview.c_str(),
                           ImGuiComboFlags_HeightLargest))
    {
      return false;
    }
    const bool changed = nameItems(getItems(), current);
    ImGui::EndCombo();
    return changed;
  };
  return app::entry(label, combo);
}

}  // namespace app
