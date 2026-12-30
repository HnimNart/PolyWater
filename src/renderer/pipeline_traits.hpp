#pragma once

// What a pipeline can do. It is registered together with the pipeline, so that
// the renderer and the UI never have to know pipelines by name.
struct PipelineTraits
{
  bool accumulates = false;  // Averages frames in AccumLinear until a change
  bool denoisesShadows = false;     // Has the shadow denoiser
  bool denoisesImage = false;       // Has the OIDN denoiser
  bool writesDepth = false;         // Fills the depth buffer
  bool usesShadowGeometry = false;  // Traces rays that only need visibility
};
