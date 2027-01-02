#pragma once

#include <filesystem>
#include <memory>

#include "backend/interfaces/render_context_interface.hpp"
#include "renderer/graph_features.hpp"
#include "renderer/image_denoiser.hpp"
#include "renderer/pipeline_traits.hpp"
#include "renderer/shader_manager.hpp"
#include "scene/scene_manager.hpp"

// Forward Declarations
namespace scene
{
class SceneResourcesManager;
}  // namespace scene
struct WindowSize;

namespace shaderio
{
struct SceneInfo;
struct PushConstant;
struct RenderParams;
}  // namespace shaderio
class IDeviceAssets;
class IToneMapper;

class IRenderer
{
public:
  virtual ~IRenderer() = default;

  // -------------------------------------------------------------------------
  // Lifecycle
  // -------------------------------------------------------------------------
  virtual void init(const std::string& mode) = 0;
  virtual void deinit() = 0;
  virtual void onResize(const WindowSize& size) = 0;
  virtual void reload() = 0;
  [[nodiscard]] virtual bool
  update(const scene::SceneResourcesManager& scene) = 0;
  virtual void reset() { m_accumulatedFrames = 0; };

  // -------------------------------------------------------------------------
  // Execution Cycle
  // -------------------------------------------------------------------------
  virtual void setRenderMode(const std::string& mode) = 0;
  virtual std::string getCurrentMode() const { return ""; };
  virtual std::vector<std::string> getAvaliableModes() const { return {}; };
  virtual void render(IRenderContext& ctx) = 0;

  // -------------------------------------------------------------------------
  // Accessors & Resources
  // -------------------------------------------------------------------------
  virtual std::shared_ptr<IDeviceAssets> deviceResources() noexcept = 0;
  virtual IToneMapper& postProcessor() noexcept = 0;
  shaderio::RenderParams& renderParams() { return m_renderParams; }
  shaderio::RasterParams& rasterParams() { return m_rasterParams; }
  RasterSettings& rasterSettings() { return m_rasterSettings; }
  ShadowDenoiseSettings& shadowDenoise() { return m_shadowDenoise; }
  // What the pipeline of the current render mode can do
  const PipelineTraits& pipelineTraits() const { return m_pipelineTraits; }
  const ShaderManager& getShaderManager() const { return m_shaderManager; }
  uint32_t getFrameCount() const { return m_accumulatedFrames; }
  int maxFrames() const { return m_maxFrames; }
  void setMaxFrames(int value) { m_maxFrames = value > 0 ? value : 0; }
  bool frameLimitReached() const
  {
    return m_maxFrames > 0 &&
           m_accumulatedFrames >= static_cast<uint32_t>(m_maxFrames);
  }

  // -------------------------------------------------------------------------
  // Output / IO
  // -------------------------------------------------------------------------
  virtual int64_t getImageDescriptor(RenderOutput output) const = 0;
  // The output that the UI samples in the next rendered frame. Set it together
  // with getting its descriptor.
  void setShownOutput(RenderOutput output) { m_shownOutput = output; }
  virtual void saveImage(const std::filesystem::path& filename,
                         int quality = 100) const = 0;

  // -------------------------------------------------------------------------
  // Denoise
  // -------------------------------------------------------------------------
  virtual void setDenoise(bool value) = 0;
  bool denoise() const { return m_denoise; }
  virtual void setImageDenoiser(ImageDenoiser denoiser) = 0;
  ImageDenoiser imageDenoiser() const { return m_imageDenoiser; }
  int denoiseInterval() const { return m_denoiseInterval; }
  void setDenoiseInterval(int value)
  {
    m_denoiseInterval = value > 1 ? value : 1;
  }

protected:
  shaderio::RenderParams m_renderParams;
  shaderio::RasterParams m_rasterParams;
  RasterSettings m_rasterSettings;
  ShadowDenoiseSettings m_shadowDenoise;
  PipelineTraits m_pipelineTraits;
  ShaderManager m_shaderManager;
  uint32_t m_accumulatedFrames = 0;
  int m_maxFrames = 0;

  bool m_denoise{false};
  ImageDenoiser m_imageDenoiser = ImageDenoiser::VkOidn;
  RenderOutput m_shownOutput = RenderOutput::ToneMapped;
  int m_denoiseInterval = 8;  // Accumulated frames between denoised images
};
