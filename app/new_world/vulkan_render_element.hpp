#pragma once

#include <memory>
#include <utility>
#include <vector>

#include <renderer/vulkan/vulkan_renderer.hpp>

#include "app/app_element_interface.hpp"
#include "app/elements/selection_picker.hpp"
#include "app/widgets/instance_editor.hpp"
#include "app/widgets/light_editor.hpp"
#include "app/widgets/lightmap_editor.hpp"
#include "app/widgets/material_editor.hpp"
#include "app/widgets/meshes_editor.hpp"
#include "app/widgets/render_editor.hpp"
#include "app/widgets/resolution_editor.hpp"
#include "app/widgets/selection_editor.hpp"
#include "app/widgets/texture_editor.hpp"
#include "core/camera.hpp"
#include "core/edit_history.hpp"
#include "scene/lightmap_controller.hpp"
#include "scene/scene_definition.hpp"
#include "scene/scene_manager.hpp"

class VulkanRendererElement : public app::IAppElement
{
public:
  /**********************************************************/
  VulkanRendererElement(std::string sceneFile,
                        std::string renderMode = "PathTracing") :
      m_sceneFile(std::move(sceneFile)), m_renderMode(std::move(renderMode))
  /**********************************************************/
  {
  }
  ~VulkanRendererElement() override = default;

  // -------------------------------------------------------------------------
  // Lifecycle & Event Hooks
  // -------------------------------------------------------------------------
  void onAttach(app::Application* app) override;
  void onDetach() override;
  void onResize(WindowSize size) override;
  void onFileDrop(const std::filesystem::path& filename,
                  glm::vec2 mousePos) override;
  void onFileSelected(const std::filesystem::path& filename);
  void saveScene();

  // -------------------------------------------------------------------------
  // Main Render Loop Steps
  // -------------------------------------------------------------------------
  void onPreRender() override;
  void onRender(const IRenderContext& ctx) override;
  void onEndFrame(const IRenderContext& frame) override;
  void onLastHeadlessFrame() override;

  // -------------------------------------------------------------------------
  // User Interface & Editor
  // -------------------------------------------------------------------------
  void onUIMenu() override;
  void onUIRender() override;

  // Picked interaction
  void onObjectPicked(const app::Selection& selection);

  // -------------------------------------------------------------------------
  // Accessors
  // -------------------------------------------------------------------------
  CameraPtr getCameraManipulator() const;
  IRenderer* getRenderer() const;
  const scene::SceneManager& getSceneManager() const;

  //

  /**********************************************************/
  void setSelectionPicker(std::shared_ptr<app::SelectionPickerElement> picker)
  /**********************************************************/
  {
    m_selectionPicker = std::move(picker);
    if (m_selectionPicker && !m_sceneManager.gltfResources().instances.empty())
    {
      m_selectionPicker->onSceneUpdate(m_sceneManager.sceneResourceManager());
    }
  }

private:
  // -------------------------------------------------------------------------
  // Internal UI & Logic Helpers
  // -------------------------------------------------------------------------

  void init();
  void clear();
  bool loadScene(const std::filesystem::path& filename);
  void processPendingResources();
  void processPendingTexture(scene::SceneResourcesManager& resourceMgr);

  // -------------------------------------------------------------------------
  // Members
  // -------------------------------------------------------------------------
  // Core components
  app::Application* m_app = nullptr;
  std::unique_ptr<vkb::VulkanRenderer> m_renderer = nullptr;
  scene::SceneManager m_sceneManager{};

  std::shared_ptr<app::SelectionPickerElement> m_selectionPicker = nullptr;

  // Editor/Render state
  bool m_hasChanged = false;

  // Widget instances (hold per-widget UI state)
  app::RenderEditor m_renderEditor;
  app::ResolutionEditor m_resolutionEditor;
  app::LightEditor m_lightEditor;
  app::MaterialEditor m_materialEditor;
  app::InstanceEditor m_instanceEditor;
  app::MeshEditor m_meshEditor;
  app::TextureEditor m_textureEditor;
  app::LightmapEditor m_lightmapEditor;
  app::SelectionEditor m_selectionEditor;

  // Undo and redo
  core::EditHistory m_history;
  std::vector<core::EditHistory::SourceId> m_sceneEdits;

  std::string m_sceneFile{};
  std::filesystem::path m_currentSceneFile{};
  scene::SceneDefinition m_sceneDefinition{};
  std::string m_renderMode{"PathTracing"};
  std::string m_modelFileToLoad{};
  std::string m_envFileToLoad{};
  std::unique_ptr<scene::LightmapController> m_lightmaps;

  struct PendingTexture
  {
    std::string filename;
    InstanceID id;
  };
  std::optional<PendingTexture> m_pendingTexture{};
};
