#include "graph_features.hpp"

#include "shaders/shared/structs.h"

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
  features.shadowDenoise = traits.denoisesShadows &&
                           settings.rasterParams.shadowDenoiserEnabled != 0;
  if (features.shadowDenoise || (traits.denoisesImage && settings.denoiseImage))
    features.toneMapInput = RenderOutput::Denoised;

  // Without a denoiser the tone map input is already the final HDR image. The
  // UI draws to the swapchain, so it can't show that one.
  if (shownOutput == RenderOutput::Denoised)
    features.shownOutput = features.toneMapInput;
  else if (isOutputAvailable(traits, shownOutput) &&
           shownOutput != RenderOutput::Swapchain)
    features.shownOutput = shownOutput;
  return features;
}
