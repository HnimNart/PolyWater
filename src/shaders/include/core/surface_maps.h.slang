#ifndef SURFACE_MAPS_H_SLANG
#define SURFACE_MAPS_H_SLANG 1

#include "shared/structs.h"

// Tangents are in world space, and the bitangent is
// cross(normal, tangent) * tangent.w. All zero means that there is none, which
// leaves the normal as it is.

// From the vertices. These fit the normal map of the model, also if its green
// channel is flipped. Instances can be mirrored.
/**********************************************************/
float4 tangentToWorld(float4 tangent, float4x4 transform)
/**********************************************************/
{
  float3x3 linear = float3x3(transform);
  return float4(mul(tangent.xyz, linear),
                determinant(linear) < 0.0f ? -tangent.w : tangent.w);
}

// For meshes without tangents, from two steps along the surface. As in glTF, the
// tangent points along U and the bitangent against V.
/**********************************************************/
float4 tangentFromUvs(float3 N, float3 step0, float3 step1, float2 uvStep0,
                      float2 uvStep1)
/**********************************************************/
{
  float area = uvStep0.x * uvStep1.y - uvStep0.y * uvStep1.x;
  float3 alongU = (step0 * uvStep1.y - step1 * uvStep0.y) * sign(area);
  float3 alongV = (step1 * uvStep0.x - step0 * uvStep1.x) * sign(area);
  return float4(alongU, dot(cross(N, alongU), alongV) < 0.0f ? 1.0f : -1.0f);
}

/**********************************************************/
float3 applyNormalMap(Material material, float3 N, float4 tangent, float3 V,
                      float3 texel)
/**********************************************************/
{
  float3 T = tangent.xyz - N * dot(N, tangent.xyz);
  float size = length(T);
  if (!(size > 0.0f))
    return N;
  T /= size;
  float3 B = cross(N, T) * (tangent.w < 0.0f ? -1.0f : 1.0f);

  float3 local = texel * 2.0f - 1.0f;
  local.xy *= material.normalScale;
  float3 mapped = normalize(T * local.x + B * local.y + N * local.z);

  // Bend it until its reflection leaves the surface. Otherwise there are black
  // spots, also where it faces away from the viewer.
  const float minUp = 0.01f;
  float3 reflected = reflect(-V, mapped);
  float up = dot(reflected, N);
  if (dot(N, V) > 0.0f && up < minUp)
    mapped = normalize(V + normalize(reflected + N * (minUp - up)));
  return mapped;
}

// Roughness and metallic of the material with its texture
/**********************************************************/
float2 applyMetallicRoughnessMap(Material material, float3 texel)
/**********************************************************/
{
  // The same limits as for the factors
  return max(texel.gb * float2(material.roughnessFactor,
                               material.metallicFactor),
             float2(1e-3f, 1e-4f));
}

#endif
