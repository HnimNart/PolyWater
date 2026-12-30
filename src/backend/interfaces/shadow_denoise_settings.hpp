#pragma once

// Settings of the denoiser for split lighting, in any pipeline that uses it
struct ShadowDenoiseSettings
{
  bool enabled = true;
  int passes = 1;
  float spatialSigma = 2.5f;
};
