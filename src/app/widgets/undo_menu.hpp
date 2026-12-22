#pragma once

#include "core/edit_history.hpp"

namespace app
{

// Edit menu with Undo and Redo, and their shortcuts. Call inside the menu bar.
void undoMenu(core::EditHistory& history);

// Stores the edits of this frame. Call after all widgets and handles were
// drawn. A drag, or the typing in one field, becomes one step.
void recordEdits(core::EditHistory& history);

}  // namespace app
