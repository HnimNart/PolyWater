#ifndef CUTOUT_H_SLANG
#define CUTOUT_H_SLANG 1

#include "shared/structs.h"

// Whether the surface has a hole here
/**********************************************************/
bool isCutOut(Material material, float2 uv)
/**********************************************************/
{
  if (material.alphaCutoff <= 0.0f)
    return false;

  float alpha = material.baseColorFactor.a;
  if (material.baseColorTextureIndex > 0)
    alpha *= textures[material.baseColorTextureIndex].SampleLevel(uv, 0).a;
  return alpha < material.alphaCutoff;
}

#endif
