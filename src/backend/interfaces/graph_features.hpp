#pragma once

#include "rhi_definitions.hpp"

// What the render graph has to do for the current settings. The graph is
// compiled again when any of this changes, so only put things here that turn
// passes on or off, or change which images they use.
struct GraphFeatures
{
  bool depthPrepass = false;
  bool splitLighting = false;  // Keep shadows and sky light in own images
  bool lightmapPreview = false;
  bool taa = false;          // Temporal anti-aliasing
  bool showNormals = false;  // Draw normals as colors instead of tone mapping
  RenderOutput litImage = RenderOutput::Linear;  // Finished lighting, no TAA
  RenderOutput toneMapInput = RenderOutput::Linear;
  RenderOutput shownOutput = RenderOutput::ToneMapped;  // Sampled by the UI

  bool operator==(const GraphFeatures&) const = default;
};
