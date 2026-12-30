#pragma once

#include <map>
#include <volk/volk.h>

#include "renderer/interfaces/render_pass_interface.hpp"
#include "renderer/interfaces/device_assets_interface.hpp"

namespace vkb
{
class VulkanContextManager;
class VulkanSceneAssetManager;

struct LightmapPreviewMesh
{
  IDeviceAssets::BufferHandle buffer;
  shaderio::MeshPrimitive primitive;
  uint32_t width;
  uint32_t height;
};

using LightmapPreviewMeshes = std::map<IDeviceAssets::MeshID, LightmapPreviewMesh>;

struct LightmapPreview
{
  LightmapPreviewMeshes meshes;
  glm::vec4 color{0.25f, 0.25f, 0.25f, 0.9f};
};

class VulkanLightmapPreviewPass final : public IRenderPass
{
public:
  VulkanLightmapPreviewPass(VulkanContextManager* context,
                            const VulkanSceneAssetManager* assets,
                            const LightmapPreview* preview);
  void init() override;
  bool isEnabled(const GraphFeatures& features) const override
  {
    return features.lightmapPreview;
  }
  void deinit() override;
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "Lightmap texel grid"; }

private:
  VulkanContextManager* m_context;
  const VulkanSceneAssetManager* m_assets;
  const LightmapPreview* m_preview;
  VkPipelineLayout m_layout{};
  VkShaderEXT m_vertexShader{};
  VkShaderEXT m_fragmentShader{};
};
}  // namespace vkb
