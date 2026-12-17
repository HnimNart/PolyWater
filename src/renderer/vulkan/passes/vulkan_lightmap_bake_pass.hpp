#pragma once

#include <memory>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "renderer/interfaces/render_pass_interface.hpp"
#include "scene/lightmap/lightmap_params.hpp"

class ShaderManager;

namespace vkb
{

class VulkanAccelerationStructures;
class VulkanContextManager;
class VulkanSceneAssetManager;
class VulkanRayTracePass;
struct LightmapBakePassState;

class LightmapBakePass : public IRenderPass
{
public:
  using State = std::shared_ptr<LightmapBakePassState>;

  static State createState(VulkanContextManager& context,
                           VulkanSceneAssetManager& assets,
                           VulkanRayTracePass& rayTracePass,
                           const scene::LightmapBakeParams& params,
                           std::vector<glm::vec4>& result);

  void init() override;
  void deinit() override;

protected:
  explicit LightmapBakePass(State state);
  State m_state;
};

class PrepareLightmapBakePass final : public LightmapBakePass
{
public:
  explicit PrepareLightmapBakePass(State state);
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override;
};

class UploadLightmapSurfacePass final : public LightmapBakePass
{
public:
  explicit UploadLightmapSurfacePass(State state);
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override;
};

class TraceLightmapRaysPass final : public LightmapBakePass
{
public:
  explicit TraceLightmapRaysPass(State state);
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override;
};

class ReadbackLightmapPass final : public LightmapBakePass
{
public:
  explicit ReadbackLightmapPass(State state);
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override;
};

class LightmapBakeGraphContext final : public IRenderContext
{
public:
  explicit LightmapBakeGraphContext(LightmapBakePass::State state);
  void submitBarriers(const std::vector<BarrierInfo>& barriers) const override;
  void activatePass(uint32_t cmdBufferIndex) override;

private:
  LightmapBakePass::State m_state;
};

}  // namespace vkb
