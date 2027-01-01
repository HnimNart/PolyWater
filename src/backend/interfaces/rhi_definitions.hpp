#pragma once

#include <cstdint>

// Generic Resource States
enum class ResourceState
{
  Undefined,
  General,         // Read/Write (e.g., Storage Image)
  RenderTarget,    // Color Attachment
  DepthRead,       // Depth Test (Read-Only)
  DepthWrite,      // Depth Write
  ShaderResource,  // Texture Sampled (Read-Only)
  TransferSrc,     // Copy Source
  TransferDst,     // Copy Dest
  Present          // Ready for Swapchain
};

// Generic Pipeline Stages
enum class PipelineStage
{
  // clang-format off
  TopOfPipe,    // The very start of the GPU command processor, before any work begins
  Vertex,       // Processing vertex shaders, input assembly, and geometry data
  Fragment,     // The pixel/fragment shader stage where lighting and texturing occur
  Compute,      // General-purpose execution for compute shaders (GPGPU)
  RayTracing,   // Acceleration structure traversal and ray shader execution (RTX/KHR)
  RenderTarget, // The hardware stage that writes final colors and depth/stencil values
  Transfer,     // Dedicated hardware for copy, blit, and memory clear operations
  AllGraphics,  // A synchronization shorthand covering the entire 3D drawing pipeline
  BottomOfPipe  // The very end of the GPU pipeline after all work is fully retired
  // clang-format on
};

enum RenderOutput : uint8_t
{
  Linear = 0,       // HDR raw
  ToneMapped = 1,   // SDR presentation
  AccumLinear = 2,  // HDR accumulated
  Denoised = 3,     // HDR clean
  Albedo = 4,       // First-hit albedo (OIDN auxiliary input)
  Normal = 5,       // First-hit world-space normal (OIDN auxiliary input)
  Unshadowed = 6,   // Lamp and area light without shadows
  ShadowRatio = 7,  // Shadowed / unshadowed light
  SkyLight = 8,     // Environment light / albedo
  ShadowRatioScratch = 9,
  SkyLightScratch = 10,
  Antialiased = 11,  // HDR after TAA
  AntialiasedPreviousFrame = 12,
  DepthBuffer = 13,  // Depth (handled separately by GBuffer)
  Swapchain = 14,    // Swapchain (handled by SwapchainManager)
  BakePositions = 15,
  BakeNormals = 16,
  BakeGeometricNormals = 17,
  BakeOutput = 18,
  Count = 19,
};

// A Generic Barrier "Instruction" calculated by the Graph
struct BarrierInfo
{
  RenderOutput resource;
  ResourceState oldState;
  PipelineStage srcStage;
  ResourceState newState;
  PipelineStage dstStage;
};

// Sentinel value for IRenderContext::activatePass().
// Passing this index ends the currently active command buffer without opening
// a new one. Used by RenderGraph at end-of-frame and by passes (e.g.
// OIDNDenoisePass) that need an intermediate CPU-side synchronisation point.
inline constexpr uint32_t kEndPassIndex = UINT32_MAX;

// This maps to enum VkIndexType
enum IndexType
{
  IndexType16 = 0,
  IndexType32 = 1,
  IndexType8 = 1000265000,
};
