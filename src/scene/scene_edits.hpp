#pragma once

#include <functional>

#include "core/edit_history.hpp"
#include "resources/scene_resources.hpp"

namespace scene
{

/**
 * @brief Makes the position, rotation, scale, material, shader type and mesh of
 * all instances undoable, and adding and removing them.
 * @param onCountChanged Called if an undo or redo adds or removes instances, so
 * that the index of an instance may now be that of another one.
 */
core::EditHistory::SourceId
trackInstances(core::EditHistory& history, SceneResourcesManager& resources,
               std::function<void()> onCountChanged = {});

// Makes edits of all materials undoable. Adding a material is not a step.
core::EditHistory::SourceId trackMaterials(core::EditHistory& history,
                                           SceneResourcesManager& resources);

// Make adding and removing meshes and textures undoable. The instances and
// materials that change with them need trackInstances() and trackMaterials().
core::EditHistory::SourceId trackMeshes(core::EditHistory& history,
                                        SceneResourcesManager& resources);
core::EditHistory::SourceId trackTextures(core::EditHistory& history,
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
