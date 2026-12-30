#pragma once

#include <volk/volk.h>

#include <array>
#include <cstdint>

// Forward declarations
class PassBuilder;

namespace vkb
{
class VulkanRenderContext;

// Color targets of the Raster and Meshlet lighting passes. fragmentMain writes
// the first three; fragmentMainSplit also writes the ones that the shadow
// denoiser needs.
inline constexpr uint32_t kUnsplitRasterTargets = 3;
inline constexpr uint32_t kMaxRasterTargets = 6;

struct RasterTargets
{
  std::array<VkRenderingAttachmentInfo, kMaxRasterTargets> attachments;
  uint32_t count = 0;
};

void declareRasterTargets(PassBuilder& builder);

[[nodiscard]] RasterTargets rasterTargets(const VulkanRenderContext& ctx);

// Writes all channels of all targets, without blending
void cmdSetRasterTargetState(VkCommandBuffer cmd);

}  // namespace vkb
