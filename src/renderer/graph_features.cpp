#include "graph_features.hpp"

#include "shaders/shared/structs.h"

/**********************************************************/
bool isSplitLightingOutput(RenderOutput output)
/**********************************************************/
{
  return output == RenderOutput::ShadowRatio ||
         output == RenderOutput::SkyLight;
}

/**********************************************************/
bool isOutputAvailable(const PipelineTraits& traits, RenderOutput output)
/**********************************************************/
{
  switch (output)
  {
    case RenderOutput::AccumLinear:
      return traits.accumulates;
    case RenderOutput::DepthBuffer:
      return traits.writesDepth;
    case RenderOutput::ShadowRatio:
    case RenderOutput::SkyLight:
      return traits.splitsLighting;
    default:
      return true;
  }
}

/**********************************************************/
GraphFeatures makeGraphFeatures(const PipelineTraits& traits,
                                const GraphSettings& settings,
                                RenderOutput shownOutput)
/**********************************************************/
{
  GraphFeatures features;
  features.depthPrepass = settings.rasterParams.depthPrepassEnabled != 0;
  features.lightmapPreview = settings.rasterParams.lightmapTexelGrid != 0;
  features.splitLighting =
      traits.splitsLighting &&
      (settings.shadowDenoise.enabled || isSplitLightingOutput(shownOutput));
  if (features.splitLighting || (traits.denoisesImage && settings.denoiseImage))
    features.toneMapInput = RenderOutput::Denoised;

  // Without a denoiser the tone map input is already the final HDR image. The
  // UI draws to the swapchain, so it can't show that one.
  if (shownOutput == RenderOutput::Denoised)
    features.shownOutput = features.toneMapInput;
  // Normals are signed, so they go through the tone mapped image as colors
  else if (shownOutput == RenderOutput::Normal)
    features.showNormals = true;
  else if (isOutputAvailable(traits, shownOutput) &&
           shownOutput != RenderOutput::Swapchain)
    features.shownOutput = shownOutput;
  return features;
}
