#pragma once

#include "shared/slang_types.h"
#include "shared/bindings.h"
#include "shared/structs.h"

#include "include/bsdf/pbr.h.slang"
#include "include/geometry/vertex_fetch.h.slang"
#include "include/core/color.h.slang"
#include "include/core/surface_maps.h.slang"

[[vk::binding(BindRaster::eHiZTexture, 1)]] Texture2D<float> hiZTexture;
[[vk::binding(BindRaster::eRasterTlas, 1)]] RaytracingAccelerationStructure topLevelAS;


struct FragmentInput
{
  float4 sv_position : SV_Position;
  float3 worldPos : POSITION;
  float3 worldNormal : NORMAL;
  float2 worldTexCoord : TEXCOORD0;
  float2 lightmapTexCoord : TEXCOORD1;
  float4 worldTangent : TANGENT;
  nointerpolation float4 debugColor: COLOR0;
  nointerpolation uint instanceIndex;
};

/**********************************************************/
float4 getWorldTangent(MeshPrimitive mesh, Instance instance, uint vertexIndex)
/**********************************************************/
{
  if (mesh.triMesh.tangents.count == 0)
    return float4(0.0f);
  return tangentToWorld(
      getAttribute<float4>(mesh.buffer, mesh.triMesh.tangents, vertexIndex),
      instance.transform);
}

struct PSout
{
  float4 color : SV_Target0;
  float4 normal : SV_Target1;
  float4 albedo : SV_Target2;
};

// SplitLightingTexels, together with the normal and albedo
struct PSoutSplit
{
  float4 sharp : SV_Target0;
  float4 normal : SV_Target1;
  float4 albedo : SV_Target2;
  float4 unshadowed : SV_Target3;
  float4 shadowRatio : SV_Target4;
  float4 skyLight : SV_Target5;
};

// Slang cannot specialize task and mesh workgroup sizes for Metal
#ifdef TARGET_METAL
#define WORKGROUP_SIZE_CONSTANT static const uint
#else
#define WORKGROUP_SIZE_CONSTANT [[vk::constant_id(0)]] const uint
#endif

struct MeshTaskPayload {
    uint meshletIndices[MAX_TASK_WORKGROUP_SIZE];
    uint instanceIndices[MAX_TASK_WORKGROUP_SIZE]; 
};
