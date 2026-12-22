#include "undo_menu.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <limits>

#include "transform_gizmo.hpp"

namespace
{

// The handles are no ImGui item, so they need their own number. ImGui IDs have
// 32 bits.
constexpr uint64_t kHandleGesture = std::numeric_limits<uint64_t>::max();

/**********************************************************/
bool isShortcutPressed(ImGuiKeyChord chord)
/**********************************************************/
{
  return ImGui::IsKeyChordPressed(chord, ImGuiInputFlags_Repeat);
}

}  // namespace

namespace app
{

/**********************************************************/
void undoMenu(core::EditHistory& history)
/**********************************************************/
{
  bool undo = false;
  bool redo = false;
  if (ImGui::BeginMenu("Edit"))
  {
    undo = ImGui::MenuItem("Undo", "Ctrl+Z", false, history.canUndo());
    redo = ImGui::MenuItem("Redo", "Ctrl+Shift+Z", false, history.canRedo());
    ImGui::EndMenu();
  }

  // Text fields have their own undo, and a drag would overwrite the result
  if (!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
      !TransformGizmo::isDragging())
  {
    undo |= isShortcutPressed(ImGuiMod_Ctrl | ImGuiKey_Z);
    redo |= isShortcutPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z) ||
            isShortcutPressed(ImGuiMod_Ctrl | ImGuiKey_Y);
  }

  if (undo)
  {
    history.undo();
  }
  else if (redo)
  {
    history.redo();
  }
}

/**********************************************************/
void recordEdits(core::EditHistory& history)
/**********************************************************/
{
  history.update(TransformGizmo::isDragging() ? kHandleGesture
                                              : ImGui::GetActiveID());
}

}  // namespace app
