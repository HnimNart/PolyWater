#include "vulkan_render_element.hpp"

// Standard Libs
#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <cstdio>
#include <iostream>
#include <random>

// Third Party
#include <imgui/imgui.h>
#include <shaders/shared/structs.h>

#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/quaternion.hpp>
#include <glm/gtx/string_cast.hpp>

#include "app/application.hpp"
#include "app/widgets/axis.hpp"
#include "app/widgets/camera.hpp"
#include "app/widgets/file_dialog.hpp"
#include "app/widgets/property_editor.hpp"
#include "app/widgets/scene_info.hpp"
#include "app/widgets/tonemapper.hpp"
#include "app/widgets/undo_menu.hpp"
#include "app/widgets/window.hpp"
#include "backend/vulkan/core/vulkan_backend.hpp"
#include "core/image.hpp"
#include "core/path_utils.hpp"
#include "core/string_utils.hpp"
#include "core/timers.hpp"
#include "renderer/interfaces/tone_mapper_interface.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"
#include "scene/scene_edits.hpp"
#include "scene/scene_loader.hpp"
#include "scene/scene_saver.hpp"
#include "widgets/tooltip.hpp"

// ============================================================================
// Lifecycle & System Initialization
// ============================================================================

/**********************************************************/
void VulkanRendererElement::onAttach(app::Application* app)
/**********************************************************/
{
  m_app = app;
  auto* backend = dynamic_cast<vkb::VulkanBackend*>(m_app->getBackend());
  assert(backend && "Backend is not vkb::VulkanBackend");
  m_renderer =
      std::make_unique<vkb::VulkanRenderer>(backend, core::getShaderDirs());
  m_sceneManager.init(m_renderer->deviceResources());
  m_lightmaps = std::make_unique<scene::LightmapController>(
      m_sceneManager.sceneResourceManager(),
      scene::LightmapController::Backend{
          [this] { return m_renderer->availableLightmapTextures(); },
          [this] { m_renderer->waitForIdle(); },
          [this](const scene::LightmapBakeParams& params)
          { return m_renderer->bakeIndirectLightmap(params); }});

  if (!loadScene(m_sceneFile))
  {
    LOGE("Could not start with the scene '%s'\n", m_sceneFile.c_str());
    std::exit(1);
  }

  auto& resources = m_sceneManager.sceneResourceManager();
  m_sceneEdits = {
      scene::trackInstances(m_history, resources,
                            [this] { m_selectionEditor.clearInstance(); }),
      scene::trackMaterials(m_history, resources),
      scene::trackMeshes(m_history, resources),
      scene::trackTextures(m_history, resources),
      scene::trackPunctualLights(m_history, resources,
                                 [this] { m_selectionEditor.clearLight(); })};
}

/**********************************************************/
void VulkanRendererElement::onDetach()
/**********************************************************/
{
  if (m_lightmaps)
    m_lightmaps->reset();
  if (m_renderer)
  {
    m_renderer->deinit();
  }
  m_sceneManager.clear();
}

/**********************************************************/
void VulkanRendererElement::clear()
/**********************************************************/
{
  if (m_lightmaps)
    m_lightmaps->reset();
  m_lightmapEditor.reset();
  m_selectionEditor.clear();
  m_renderer->clear();
  m_sceneManager.clear();
}

/**********************************************************/
void VulkanRendererElement::onResize(WindowSize size)
/**********************************************************/
{
  m_renderer->onResize(size);
}

// ============================================================================
// Scene Management & Loading
// ============================================================================

/**********************************************************/
void VulkanRendererElement::onFileDrop(const std::filesystem::path& filename,
                                       glm::vec2 mousePos)
/**********************************************************/
{
  std::string ext = filename.extension().string();
  core::toLower(ext);
  if (ext == ".json")
  {
    LOGI("Scene File dropped: %s\n", filename.c_str());
    m_sceneFile = filename;
  }
  else if (ext == ".obj" || ext == ".gltf" || ext == ".glb")
  {
    LOGI("Model File dropped: %s\n", filename.c_str());
    m_modelFileToLoad = filename;
  }
  else if (ext == ".hdr")
  {
    LOGI("Env File dropped: %s\n", filename.c_str());
    m_envFileToLoad = filename;
  }
  else if (ext == ".png" || ext == ".jpg")
  {
    assert(m_selectionPicker);
    std::optional<InstanceID> id = m_selectionPicker->pickInstance(mousePos);
    m_pendingTexture.emplace(
        PendingTexture{.filename = filename, .id = id.value_or(-1)});
  }
  else
  {
    LOGI("Error: Dropped file is not a recognised file ( %s )\n",
         filename.c_str());
  }
}

/**********************************************************/
void VulkanRendererElement::onFileSelected(
    const std::filesystem::path& filename)
/**********************************************************/
{
  onFileDrop(filename, {0, 0});
}

/**********************************************************/
void VulkanRendererElement::saveScene()
/**********************************************************/
{
  std::filesystem::path filepath =
      app::windowSaveFileDialog(m_app->getWindowHandle(), "Save Scene",
                                "JSON Scene|*.json", m_currentSceneFile);
  if (filepath.empty())
  {
    return;
  }
  if (filepath.extension().empty())
  {
    filepath += ".json";
  }

  if (scene::SceneSaver::save(filepath, m_sceneDefinition,
                              m_sceneManager.sceneResourceManager(),
                              *m_sceneManager.camera()))
  {
    m_currentSceneFile = filepath;
    LOGI("Successfully saved scene: %s\n", filepath.string().c_str());
  }
}

/**********************************************************/
bool VulkanRendererElement::loadScene(const std::filesystem::path& filePath)
/**********************************************************/
{
  if (filePath.empty())
  {
    throw std::runtime_error("Empty filepath given to LoadScene()");
  }
  SCOPED_TIMER_FUNC();
  scene::SceneDefinition sceneDefinition;
  auto filepath = core::findFile(filePath, core::getSceneDir());
  try
  {
    bool ok = scene::SceneLoader::load(filepath, sceneDefinition);
    if (!ok)
    {
      return false;
    }
    LOGI("Successfully loaded: %s\n", filepath.c_str());
    clear();
    m_sceneDefinition = sceneDefinition;
    m_currentSceneFile = filepath;
  }
  catch (const std::exception& e)
  {
    LOGE("Failed to load scene from %s: %s\n", filepath.c_str(), e.what());
    return false;
  }

  m_sceneManager.buildSceneFromDefinition(sceneDefinition,
                                          core::getAssetDirs());

  // Procedural "Spiral" Generation for default scene, unless it was saved
  if (filePath.filename() == "default_scene.json" &&
      !sceneDefinition.instancesComplete)
  {
    scene::SceneResourcesManager& scene_resources =
        m_sceneManager.sceneResourceManager();
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_real_distribution<float> disScale(0.1f, 1.0f);

    const int numInstances = 1000;
    const float goldenAngle = 2.39996323f;
    const float spread = 0.8f;
    const float centerOpenRadius = 5.0f;

    for (int i = 0; i < numInstances; ++i)
    {
      float t = (float) i;
      float r = centerOpenRadius + (spread * std::sqrt(t));
      float theta = t * goldenAngle;

      float x = r * std::cos(theta);
      float z = r * std::sin(theta);
      float y = std::sin(r * 0.5f) * 2.0f + 2.0f;

      glm::vec3 pos = glm::vec3(x, y, z);
      float hue = std::fmod(theta * 0.1f, 1.0f);
      glm::vec3 color =
          glm::vec3(0.5f + 0.5f * std::cos(6.28f * (hue + 0.00f)),
                    0.5f + 0.5f * std::cos(6.28f * (hue + 0.33f)),
                    0.5f + 0.5f * std::cos(6.28f * (hue + 0.67f)));

      std::string baseObject = "Sphere";
      std::string name = baseObject + std::to_string(i);
      MaterialID matId = scene_resources.addMaterial(
          {.baseColorFactor = glm::vec4(color, 1.0f),
           .ior = glm::vec3(1.3f),
           .metallicFactor = (i % 2 == 0) ? 1.0f : 1e-4f,
           .roughnessFactor = 0.1f + (r / 30.0f),
           .sigma_t = glm::vec3((r / 20.0f) * 10.0f)},
          name);

      scene_resources.addInstance(
          {.translation = pos,
           .scale = glm::vec3(disScale(gen) * 0.8f),
           .materialIndex = matId,
           .meshIndex = scene_resources.getMeshIDFromName(baseObject),
           .hit_group = MaterialType::eVolumetric},
          name);
    }
  }

  m_sceneManager.sceneResourceManager().finalizeSceneResources();

  m_renderer->init(m_renderMode);
  m_lightmaps->load(filepath);
  // After the lightmaps, because they can replace meshes
  if (m_selectionPicker)
  {
    m_selectionPicker->onSceneUpdate(m_sceneManager.sceneResourceManager());
  }
  m_sceneFile.clear();
  return true;
}

// ============================================================================
// Frame Loop Callbacks
// ============================================================================

/**********************************************************/
void VulkanRendererElement::onPreRender()
/**********************************************************/
{
  processPendingResources();
  m_hasChanged |= m_sceneManager.camera()->isDirty();
  if (m_hasChanged)
  {
    m_sceneManager.camera()->setClean();
  }
  m_hasChanged |= m_renderer->update(m_sceneManager.sceneResourceManager());
  const bool lightmapsChanged = m_lightmaps->update();
  m_hasChanged |= lightmapsChanged;
  if (lightmapsChanged &&
      m_sceneManager.sceneResourceManager().requireRebuild())
    m_hasChanged |= m_renderer->update(m_sceneManager.sceneResourceManager());
  bool texelGrid = m_lightmapEditor.texelGridActive(*m_lightmaps);
  if (texelGrid)
  {
    try
    {
      m_renderer->updateLightmapPreview(*m_lightmaps);
    }
    catch (const std::exception& e)
    {
      LOGW("Lightmap texel preview failed: %s\n", e.what());
      m_lightmapEditor.failTexelGrid(e.what());
      texelGrid = false;
    }
  }
  if (m_renderer->rasterSettings().lightmapTexelGrid != texelGrid)
  {
    m_renderer->rasterSettings().lightmapTexelGrid = texelGrid;
    m_hasChanged = true;
  }
  if (m_hasChanged)
  {
    m_renderer->reset();
  }
  m_sceneManager.onPreRender();
  if (!m_app->isHeadless())
    m_lightmapEditor.renderWindow(*m_lightmaps,
                                  m_sceneManager.sceneResourceManager(),
                                  *m_renderer->deviceResources());
}

/**********************************************************/
void VulkanRendererElement::onRender(const IRenderContext& ctx)
/**********************************************************/
{
  if (!m_renderer || m_app->isPaused())
  {
    return;
  }

  shaderio::PushConstant pushValues{};
  IRenderContext& ctx_ref = const_cast<IRenderContext&>(ctx);
  ctx_ref.pushValues = pushValues;
  ctx_ref.sceneResources = m_sceneManager.getScenePtr();

  m_renderer->render(ctx_ref);
}

/**********************************************************/
void VulkanRendererElement::onEndFrame(const IRenderContext&)
/**********************************************************/
{
}

/**********************************************************/
void VulkanRendererElement::onLastHeadlessFrame()
/**********************************************************/
{
  m_renderer->saveImage(
      core::getExecutablePath().replace_extension(".jpg").string());
}

// ============================================================================
// User Interface (ImGui)
// ============================================================================

/**********************************************************/
void VulkanRendererElement::onUIRender()
/**********************************************************/
{
  namespace PE = app;
  m_hasChanged = false;

  // --- Shared Variable Extractions ---
  auto& resourceManager = m_sceneManager.sceneResourceManager();
  std::shared_ptr<core::CameraManipulator> camera = m_sceneManager.camera();
  auto* renderer = m_renderer.get();

  // --- VIEWPORT WINDOW ---
  m_selectionEditor.beginFrame(resourceManager);
  if (ImGui::Begin("Viewport") && !m_app->isPaused())
  {
    // Both for the same output, since the settings below can still change it
    const RenderOutput output = m_renderEditor.currentOutput();
    renderer->setShownOutput(output);
    ImTextureID outputId = ImTextureID(renderer->getImageDescriptor(output));
    const WindowSize& imageSize = m_app->getViewportSize();
    const ImRect imageRect = app::viewportImageRect(
        *ImGui::GetCurrentWindow(),
        float(imageSize.width) / float(imageSize.height));
    ImGui::SetCursorScreenPos(imageRect.Min);
    ImGui::Image(outputId, imageRect.GetSize());
    const ImVec2 viewportMin = ImGui::GetItemRectMin();
    const ImVec2 viewportSize = ImGui::GetItemRectSize();
    m_lightEditor.renderGizmos(resourceManager.getPunctualLights(), *camera,
                               viewportMin, viewportSize);
    app::drawAxis(camera->getViewProjection());
    m_selectionEditor.renderHandles(resourceManager, *camera, viewportMin,
                                    viewportSize);
  }
  ImGui::End();
  m_selectionEditor.renderWindow(resourceManager,
                                 renderer->getShaderManager().getRegistry());

  if (m_selectionPicker)
  {
    m_selectionPicker->setLightsPickable(m_lightEditor.showGizmos());
    m_selectionPicker->setBlocked(m_selectionEditor.isGizmoHovered());
  }

  // --- SETTINGS WINDOW ---
  if (ImGui::Begin("Settings"))
  {
    if (ImGui::BeginTabBar("SettingTabs"))
    {
      // --- RENDERING ---
      if (ImGui::BeginTabItem("Render"))
      {

        if (ImGui::CollapsingHeader("Render", ImGuiTreeNodeFlags_DefaultOpen))
        {
          std::optional<WindowSize> resolution = m_app->getResolution();
          if (m_resolutionEditor.render(resolution, m_app->getViewportSize()))
          {
            m_app->setResolution(resolution);
          }
          m_hasChanged |= m_renderEditor.render(resourceManager, renderer);
        }
        m_hasChanged |=
            m_lightmapEditor.render(*m_lightmaps, renderer->rasterParams(),
                                    renderer->lightmapPreview().color);

        if (ImGui::CollapsingHeader("Tonemapper",
                                    ImGuiTreeNodeFlags_DefaultOpen))
        {
          app::tonemapperWidget(renderer->postProcessor().data());
        }
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
  }
  ImGui::End();

  // --- SCENE WINDOW ---
  if (ImGui::Begin("Scene"))
  {
    if (ImGui::BeginTabBar("SceneTabBar"))
    {

      // --- CAMERA ---
      if (ImGui::BeginTabItem("Camera"))
      {
        m_hasChanged |= app::cameraWidget(camera);
        ImGui::EndTabItem();
      }

      // --- INFO ---
      if (ImGui::BeginTabItem("Info"))
      {
        app::sceneInfoWidget(resourceManager);
        ImGui::EndTabItem();
      }

      // --- LIGHTS ---
      if (ImGui::BeginTabItem("Lights"))
      {
        m_lightEditor.render(resourceManager, m_renderer->deviceResources());
        ImGui::EndTabItem();
      }

      // --- MATERIALS ---
      if (ImGui::BeginTabItem("Materials"))
      {
        m_materialEditor.render(resourceManager);
        ImGui::EndTabItem();
      }

      // --- INSTANCES ---
      if (ImGui::BeginTabItem("Instances"))
      {
        m_instanceEditor.render(resourceManager,
                                renderer->getShaderManager().getRegistry(),
                                m_selectionEditor);
        ImGui::EndTabItem();
      }

      // --- MESHES ---
      if (ImGui::BeginTabItem("Meshes"))
      {
        const auto addFile = [this]
        {
          m_modelFileToLoad =
              app::windowOpenFileDialog(m_app->getWindowHandle(), "Add Mesh",
                                        "Models|*.obj;*.gltf;*.glb");
        };
        m_meshEditor.render(resourceManager, m_selectionEditor, addFile);
        ImGui::EndTabItem();
      }

      if (ImGui::BeginTabItem("Textures"))
      {
        const auto addFile = [this]
        {
          const auto file = app::windowOpenFileDialog(
              m_app->getWindowHandle(), "Add Texture", "Images|*.png;*.jpg");
          if (!file.empty())
          {
            m_pendingTexture = PendingTexture{
                .filename = file, .id = static_cast<InstanceID>(-1)};
          }
        };
        m_textureEditor.render(resourceManager, m_renderer->deviceResources(),
                               addFile);
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
  }
  ImGui::End();

  app::recordEdits(m_history);
}

/**********************************************************/
void VulkanRendererElement::onUIMenu()
/**********************************************************/
{
  app::undoMenu(m_history);

  bool reload = false;
  if (ImGui::BeginMenu("Tools"))
  {
    reload |= ImGui::MenuItem("Reload Shaders", "F5");
    ImGui::EndMenu();
  }
  reload |= ImGui::IsKeyPressed(ImGuiKey_F5);

  if (reload)
    m_renderer->reload();
}

// ============================================================================
// Accessors & Interaction
// ============================================================================

/**********************************************************/
IRenderer* VulkanRendererElement::getRenderer() const
/**********************************************************/
{
  return m_renderer.get();
}

/**********************************************************/
const scene::SceneManager& VulkanRendererElement::getSceneManager() const
/**********************************************************/
{
  return m_sceneManager;
}

/**********************************************************/
CameraPtr VulkanRendererElement::getCameraManipulator() const
/**********************************************************/
{
  return m_sceneManager.camera();
}

/**********************************************************/
void VulkanRendererElement::onObjectPicked(const app::Selection& selection)
/**********************************************************/
{
  m_selectionEditor.select(selection);
}

/**********************************************************/
void VulkanRendererElement::processPendingResources()
/**********************************************************/
{
  auto& resourceMgr = m_sceneManager.sceneResourceManager();

  // Scene Loading
  if (!m_sceneFile.empty())
  {
    if (!loadScene(m_sceneFile))
    {
      m_sceneFile.clear();
      return;
    }
    m_sceneFile.clear();
    // The steps refer to instances and lights of the old scene
    for (const core::EditHistory::SourceId source : m_sceneEdits)
    {
      m_history.clear(source);
    }
  }

  // Model Loading
  if (!m_modelFileToLoad.empty())
  {
    resourceMgr.loadModel(m_modelFileToLoad, "", true);
    resourceMgr.finalizeSceneResources();
    if (m_selectionPicker)
    {
      m_selectionPicker->onSceneUpdate(resourceMgr);
    }
    m_modelFileToLoad.clear();
  }

  // Environment/Lighting Map
  if (!m_envFileToLoad.empty())
  {
    resourceMgr.loadEnvmap(m_envFileToLoad);
    m_envFileToLoad.clear();
  }

  // Material Texture Assignment
  if (m_pendingTexture)
  {
    processPendingTexture(resourceMgr);
  }
}

/**********************************************************/
void VulkanRendererElement::processPendingTexture(
    scene::SceneResourcesManager& resourceMgr)
/**********************************************************/
{
  if (!m_pendingTexture)
  {
    LOGW("Texture Process Skip: No pending texture request found.");
    return;
  }
  const auto& filename = m_pendingTexture->filename;
  const auto instanceId = m_pendingTexture->id;

  // Validation
  if (filename.empty())
  {
    LOGW("Texture Load Warning: Empty filename provided (Instance ID: %d)\n",
         instanceId);
    m_pendingTexture.reset();
    return;
  }

  // Resource Management
  std::string name = core::getLowercasedStem(filename);
  TextureID textureId = resourceMgr.loadTexture(name, filename);

  if (textureId == -1)
  {
    LOGE("Texture Load Failure: Could not load '%s'\n", filename.c_str());
    m_pendingTexture.reset();
    return;
  }

  // Log successful addition
  LOGI("Texture Registered: [ID: %d] [Name: %s] [Path: %s]\n", textureId,
       name.c_str(), filename.c_str());

  // Material Assignment (if an instance ID was provided)
  if (instanceId != -1)
  {
    const auto& instances = resourceMgr.getInstances();

    if (instanceId < (int) instances.size())
    {
      MaterialID materialId = instances[instanceId].materialIndex;
      const auto& materials = resourceMgr.getMaterials();

      if (materialId < materials.size())
      {
        shaderio::Material material = materials[materialId];
        material.baseColorTextureIndex = textureId;
        resourceMgr.setMaterial(materialId, material);

        LOGI("Material Assignment: Instance %d (Material %d) updated with "
             "Texture %d\n",
             instanceId, materialId, textureId);
      }
      else
      {
        LOGW("Material Assignment Failure: Invalid Material ID %d for Instance "
             "%d\n",
             materialId, instanceId);
      }
    }
    else
    {
      LOGW("Material Assignment Failure: Invalid Instance ID %d\n", instanceId);
    }
  }

  m_pendingTexture.reset();
}
