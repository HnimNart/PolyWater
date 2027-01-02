#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>

#include "backend/interfaces/device_assets_interface.hpp"
#include "core/camera.hpp"
#include "light_editor.hpp"
#include "renderer/shader_manager.hpp"
#include "scene/resources/scene_resources.hpp"
#include "selection_editor.hpp"
#include "transform_fields.hpp"

namespace app
{

// Window that shows and edits whatever is selected.
class Inspector
{
public:
  struct Context
  {
    scene::SceneResourcesManager& resources;
    const std::map<MaterialType, MaterialEntry>& shaderRegistry;
    std::shared_ptr<IDeviceAssets> deviceResources;
    std::shared_ptr<core::CameraManipulator>& camera;
    LightEditor& lightEditor;
  };

  // Returns true if the camera changed.
  bool render(const Context& context, SelectionEditor& selection);

private:
  using GoTo = std::function<void(const Selection&)>;

  static void renderHeader(const scene::SceneResourcesManager& resources,
                           SelectionEditor& selection);
  // These return true if the selected objects should be removed
  bool renderInstances(const Context& context, SelectionEditor& selection,
                       const GoTo& goTo);
  bool renderLight(const Context& context, SelectionEditor& selection);
  static bool renderMesh(const Context& context, MeshID id,
                         SelectionEditor& selection, const GoTo& goTo);
  static bool renderTexture(const Context& context, TextureID id,
                            const GoTo& goTo);
  static void renderMaterial(const Context& context, MaterialID id,
                             const GoTo& goTo);
  static void renderInstanceList(const Context& context,
                                 uint32_t shaderio::Instance::* member,
                                 uint32_t id, SelectionEditor& selection,
                                 const GoTo& goTo);

  CachedField m_field;  // Rotation or direction being edited
  uint64_t m_revision = 0;
};

}  // namespace app
