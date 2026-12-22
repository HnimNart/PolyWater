#pragma once

#include <functional>

#include "core/edit_history.hpp"
#include "resources/scene_resources.hpp"

namespace scene
{

// Makes the position, rotation, scale, material, shader type and mesh of all
// instances undoable. Adding an instance is not a step.
core::EditHistory::SourceId trackInstances(core::EditHistory& history,
                                           SceneResourcesManager& resources);

/**
 * @brief Makes edits, additions and removals of punctual lights undoable.
 * @param onCountChanged Called if an undo or redo adds or removes a light, so
 * that the index of a light may now be that of another one.
 */
core::EditHistory::SourceId
trackPunctualLights(core::EditHistory& history,
                    SceneResourcesManager& resources,
                    std::function<void()> onCountChanged);

}  // namespace scene
