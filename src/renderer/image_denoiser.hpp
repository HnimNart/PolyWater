#pragma once

// The implementations of the OIDN denoiser, which give nearly the same image
enum class ImageDenoiser
{
  VkOidn,  // As Vulkan compute shaders
  Oidn     // Intel's library, which runs outside of Vulkan
};
