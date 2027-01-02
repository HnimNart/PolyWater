#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "app/elements/selection_picker.hpp"
#include "scene/resources/scene_resources.hpp"
#include "transform_gizmo.hpp"

// Forward declarations
namespace core
{
class CameraManipulator;
}

namespace app
{

// Icon and name for a kind of object
[[nodiscard]] const char* selectionIcon(Selection::Type type);
[[nodiscard]] const char* selectionKind(Selection::Type type);

// Knows what is selected and what was before, and draws the handles of the
// selected object over the scene. The Inspector window shows the details.
class SelectionEditor
{
public:
  // --- Selecting ---
  void select(const Selection& selection);
  // Several at once, in ascending order
  void selectInstances(std::vector<InstanceID> ids);
  void toggleInstance(InstanceID id);
  void clear();
  void clearLight();     // Keeps another selection, but forgets all lights
  void clearInstance();  // Keeps another selection
  void reset();          // Also forgets what was selected before

  // --- Back and forward ---
  enum class Direction : int8_t
  {
    eBack = -1,
    eForward = 1
  };
  [[nodiscard]] bool canStep(const scene::SceneResourcesManager& resources,
                             Direction direction) const;
  void step(const scene::SceneResourcesManager& resources, Direction direction);

  // --- Accessors ---
  // The first one, if several instances are selected
  [[nodiscard]] const Selection& current() const { return m_selection; }
  // All selected instances, in ascending order
  [[nodiscard]] const std::vector<InstanceID>& instances() const
  {
    return m_instances;
  }
  [[nodiscard]] bool isSelected(const Selection& selection) const;
  // Changes with every selection, also if it is the same object again
  [[nodiscard]] uint64_t revision() const { return m_revision; }

  // --- Editing ---
  // Goes to all selected instances if the target is one of them
  void assignMaterial(scene::SceneResourcesManager& resources,
                      InstanceID target, MaterialID material) const;
  void removeSelected(scene::SceneResourcesManager& resources);

  // Call once per UI frame, before the viewport window is opened.
  void beginFrame(const scene::SceneResourcesManager& resources);

  // Draws the handles and handles the keys. Call last inside the viewport
  // window.
  void renderHandles(scene::SceneResourcesManager& resources,
                     const core::CameraManipulator& camera, ImVec2 viewportMin,
                     ImVec2 viewportSize);

  // Buttons for the handles of the selected instance or light
  void renderTools(const scene::SceneResourcesManager& resources);

  // True if the mouse is on, or dragging, a handle.
  [[nodiscard]] bool isGizmoHovered() const { return m_gizmo.isHovered(); }

private:
  struct HistoryEntry
  {
    Selection selection;
    // Instances are found by name, because removing one moves the others
    std::vector<std::string> instances;

    bool operator==(const HistoryEntry&) const = default;
  };

  void change(const Selection& selection, std::vector<InstanceID> ids);
  void record(const scene::SceneResourcesManager& resources);
  [[nodiscard]] std::optional<size_t>
  findStep(const scene::SceneResourcesManager& resources,
           Direction direction) const;
  // The selected light, or nullptr
  [[nodiscard]] const shaderio::PunctualLight*
  selectedLight(const scene::SceneResourcesManager& resources) const;
  void handleKeys(scene::SceneResourcesManager& resources);

  Selection m_selection{};
  std::vector<InstanceID> m_instances;
  uint64_t m_revision = 0;

  std::vector<HistoryEntry> m_history;
  size_t m_historyIndex = 0;  // The current entry, or the last one if cleared
  bool m_recordPending = false;
  bool m_replaceEntry = false;  // Adding to a group is one step

  TransformGizmo m_gizmo;
  size_t m_instanceCount = 0;
  size_t m_lightCount = 0;
  bool m_popupWasOpen = false;
};

}  // namespace app
