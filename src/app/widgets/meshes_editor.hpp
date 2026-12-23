#pragma once

#include <functional>

#include "asset_widgets.hpp"
#include "scene/resources/scene_resources.hpp"

namespace app
{

class SelectionEditor;

class MeshEditor
{
public:
  // addFile is called to let the user choose a model to load.
  void render(scene::SceneResourcesManager& resources,
              SelectionEditor& selection, const std::function<void()>& addFile);

private:
  NameFilter m_filter;
};

}  // namespace app
