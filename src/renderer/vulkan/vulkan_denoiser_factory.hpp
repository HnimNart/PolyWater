#pragma once

#include <memory>

#include "renderer/image_denoiser.hpp"
#include "renderer/interfaces/denoise_pass_interface.hpp"

namespace vkb
{

class VulkanContextManager;

/**
 * @brief Creates the pass of the chosen denoiser.
 * @return The pass, or nullptr if the device does not support the denoiser.
 */
[[nodiscard]] std::unique_ptr<IDenoisePass>
createDenoisePass(ImageDenoiser denoiser, VulkanContextManager* context);

}  // namespace vkb
