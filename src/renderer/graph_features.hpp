#pragma once

#include "backend/interfaces/graph_features.hpp"
#include "backend/interfaces/shadow_denoise_settings.hpp"
#include "pipeline_traits.hpp"

// Forward declarations
namespace shaderio
{
struct RasterParams;
}

// The settings that can turn passes or images on or off
struct GraphSettings
{
  const shaderio::RasterParams& rasterParams;
  const ShadowDenoiseSettings& shadowDenoise;
  bool denoiseImage = false;  // With OIDN
};

/**
 * @brief Works out what the graph of a pipeline needs.
 * @param shownOutput The output that the user wants to see
 */
[[nodiscard]] GraphFeatures makeGraphFeatures(const PipelineTraits& traits,
                                              const GraphSettings& settings,
                                              RenderOutput shownOutput);

// Whether the pipeline has something to show for the output
[[nodiscard]] bool isOutputAvailable(const PipelineTraits& traits,
                                     RenderOutput output);

// Whether the output is one of the images that the shadow denoiser blurs
[[nodiscard]] bool isSplitLightingOutput(RenderOutput output);
