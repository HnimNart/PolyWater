#pragma once

#include "slang_types.h"

NAMESPACE_SHADERIO_BEGIN()

// Bindings of shadow_denoise.slang. Sampled images come first, then storage
// images.
enum BindShadowDenoise
{
  eInSharp = 0,
  eInNormal,
  eInAlbedo,
  eInDepth,
  eInUnshadowed,
  eInShadowRatio,
  eInSkyLight,
  eOutShadowRatio,
  eOutSkyLight,
  eOutColor,
  eShadowDenoiseBindingCount
};

enum class ShadowDenoiseStep : int
{
  eCombine,  // Add the split lighting back together without blurring it
  eBlurHorizontal,
  eBlurVertical,
  eBlurVerticalAndCombine
};

struct ShadowDenoisePush
{
  ShadowDenoiseStep step;
  int sampleSpacing;
  float spatialSigma;
  int showBuffers;  // The last blur also stores the blurred lighting
};

NAMESPACE_SHADERIO_END()
