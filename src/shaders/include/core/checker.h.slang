#ifndef CHECKER_H_SLANG
#define CHECKER_H_SLANG 1

#include "shared/structs.h"

// Base color of the material without its texture. The footprint is the size of
// a pixel in UV space: squares smaller than that blend together instead of
// flickering. Use 0 for rays, where many samples do the same.
/**********************************************************/
float3 getBaseColor(Material material, float2 uv, float2 footprint)
/**********************************************************/
{
  float3 color = material.baseColorFactor.xyz;
  if (material.checkerScale <= 0.0f)
    return color;

  // The pattern averaged over a box as large as the footprint
  float2 p = uv * material.checkerScale;
  float2 width = max(footprint * material.checkerScale, float2(1e-3f));
  float2 edges = 2.0f *
                 (abs(frac((p - 0.5f * width) * 0.5f) - 0.5f) -
                  abs(frac((p + 0.5f * width) * 0.5f) - 0.5f)) /
                 width;
  return lerp(color, material.checkerColor, 0.5f - 0.5f * edges.x * edges.y);
}

#endif
