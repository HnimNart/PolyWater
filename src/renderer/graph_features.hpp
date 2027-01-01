#pragma once

#include "backend/interfaces/denoise_settings.hpp"
#include "backend/interfaces/graph_features.hpp"
#include "pipeline_traits.hpp"

// Settings of the raster pipelines that no shader needs
struct RasterSettings
{
  bool depthPrepass = true;
  bool lightmapTexelGrid = false;
  bool taa = true;
};

// The settings that can turn passes or images on or off
struct GraphSettings
{
  const RasterSettings& raster;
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
