#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "asset_widgets.hpp"
#include "scene/resources/scene_resources.hpp"
#include "selection_editor.hpp"

namespace app
{

/**
 * @brief Makes the last item a target for materials of the Scene window.
 * @return The material that was dropped on it in this frame, if any.
 */
std::optional<MaterialID> materialDropTarget();

// Window with everything in the scene. The Inspector shows what is selected.
class SceneList
{
public:
  // The callbacks let the user choose a file to load.
  void render(scene::SceneResourcesManager& resources,
              SelectionEditor& selection, const std::function<void()>& addMesh,
              const std::function<void()>& addTexture);

private:
  // Dimmed text at the end of a row, with a color in front of it
  struct Detail
  {
    std::string text;
    std::optional<ImVec4> color{};
  };
  struct Group
  {
    Selection::Type type;
    const char* name;
    std::function<std::string(uint32_t)> nameOf;
    std::function<Detail(uint32_t)> detailOf;
  };

  // Header with a count and a button to add one. Returns true if it was
  // clicked.
  bool renderGroup(const Group& group, const std::vector<uint32_t>& ids,
                   scene::SceneResourcesManager& resources,
                   SelectionEditor& selection, bool canAdd = true);
  void renderRow(const Group& group, const std::vector<uint32_t>& ids,
                 size_t row, scene::SceneResourcesManager& resources,
                 SelectionEditor& selection);
  void clickInstance(const std::vector<InstanceID>& shown, size_t row,
                     SelectionEditor& selection);

  NameFilter m_filter;
  InstanceID m_rangeStart = 0;  // Last one clicked without Shift
};

}  // namespace app
