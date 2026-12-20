#pragma once

// Keep the position calculation identical in the depth and lighting shaders.
/**********************************************************/
float4 rasterClipPosition(float3 position, float4x4 transform,
                          float4x4 viewProj, out float4 worldPosition)
/**********************************************************/
{
  precise float4 world = mul(float4(position, 1.0), transform);
  precise float4 clip = mul(world, viewProj);
  worldPosition = world;
  return clip;
}
