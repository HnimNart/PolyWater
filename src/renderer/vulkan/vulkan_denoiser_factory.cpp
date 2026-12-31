#include "vulkan_denoiser_factory.hpp"

#include "renderer/vulkan/passes/vulkan_oidn_denoise_pass.hpp"
#include "renderer/vulkan/passes/vulkan_vk_oidn_denoise_pass.hpp"

namespace vkb
{

/**********************************************************/
std::unique_ptr<IDenoisePass> createDenoisePass(ImageDenoiser denoiser,
                                                VulkanContextManager* context)
/**********************************************************/
{
  switch (denoiser)
  {
    case ImageDenoiser::VkOidn:
      return VkOidnDenoisePass::create(context);
    case ImageDenoiser::Oidn:
      return OIDNDenoisePass::create(context);
  }
  return nullptr;
}

}  // namespace vkb
