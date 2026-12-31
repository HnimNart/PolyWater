#pragma once

#include <cstdint>

// Settings of the denoiser for split lighting, in any pipeline that uses it
struct ShadowDenoiseSettings
{
  bool enabled = true;
  int passes = 1;
  float spatialSigma = 2.5f;
};

// What the image denoiser needs to know to decide if a frame is worth denoising
struct DenoiseFrame
{
  uint32_t frameIndex = 0;  // Frames accumulated before this one
  uint32_t maxFrames = 0;   // Accumulation stops at this many, 0 if unlimited
  uint32_t interval = 1;    // Frames between two denoised images
};
