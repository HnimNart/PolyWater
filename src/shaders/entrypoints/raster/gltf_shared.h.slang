#pragma once

#include "shared/slang_types.h"
#include "shared/bindings.h"
#include "shared/structs.h"

#include "include/bsdf/pbr.h.slang"
#include "include/geometry/vertex_fetch.h.slang"
#include "include/light/lights.h.slang"
#include "include/core/color.h.slang"

[[vk::binding(BindRaster::eHiZTexture, 1)]] Texture2D<float> hiZTexture;
[[vk::binding(BindRaster::eHiZSampler, 1)]] SamplerState hiZSampler;
[[vk::binding(BindRaster::eRasterTlas, 1)]] RaytracingAccelerationStructure topLevelAS;


struct FragmentInput
{
  float4 sv_position : SV_Position;
  float3 worldPos : POSITION;
  float3 worldNormal : NORMAL;
  float2 worldTexCoord : TEXCOORD0;
  float2 lightmapTexCoord : TEXCOORD1;
  nointerpolation float4 debugColor: COLOR0;
  nointerpolation uint instanceIndex;
};

struct PSout
{
  float4 color : SV_Target0;
  float4 normal : SV_Target1;
  float4 albedo : SV_Target2;
};

#define TASK_WORKGROUP_SIZE 32


struct MeshTaskPayload {
    uint meshletIndices[TASK_WORKGROUP_SIZE];
    uint instanceIndices[TASK_WORKGROUP_SIZE]; 
};
