/*
 * Copyright (c) 2023-2025, NVIDIA CORPORATION.  All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * SPDX-FileCopyrightText: Copyright (c) 2023-2025, NVIDIA CORPORATION.
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#ifdef __cplusplus
#define CHECK_STRUCT_ALIGNMENT(_s) static_assert(sizeof(_s) % 8 == 0);
#elif defined(__SLANG__)
#define CHECK_STRUCT_ALIGNMENT(_s)
#else
#define CHECK_STRUCT_ALIGNMENT(_s)

#define BUFFER_REF_DECL(_type)                                                 \
  layout(buffer_reference, scalar) buffer _type##Buffer                        \
  {                                                                            \
    _type o[];                                                                 \
  };

#define BUFFER_REF(_type, _addr) _type##Buffer(_addr).o

#endif

#include "sky_io.h.slang"
#include "slang_types.h"

#define MAX_LIGHTS 64
#define MAX_SCENE_TEXTURES 4096
// Which instances a ray can hit
#define RAY_MASK_OPAQUE 0x01
#define RAY_MASK_CUTOUT 0x02
#define MAX_TASK_WORKGROUP_SIZE 32  // Meshlets that fit in the task payload

enum class MaterialType : uint16_t
{
  eDiffuse,
  eGltfPbr,
  eNormals,
  eDieletrics,
  eMirror,
  eVolumetric,
  eEmissive,
  eCount
};

NAMESPACE_SHADERIO_BEGIN()

// Ray payload structure
struct HitPayload
{
  float3 color;
  float3 weight;
  int depth;
  int seed;
  int emit;
  bool bakeIndirect;
  float previousBsdfPdf;
  float3 nextRayOrigin;
  float3 nextRayDir;
  bool stop;
  float3 albedo;
  float3 normal;
};

struct ShadowPayload
{
  bool isHit;
};

struct BufferView
{
  uint32_t offset;
  uint32_t count;
  uint32_t byteStride;
};

struct TriangleMesh
{
  BufferView indices;
  BufferView positions;
  BufferView normals;
  BufferView colorVert;
  BufferView texCoords;
  BufferView tangents;
  BufferView lightmapUvs;
  uint32_t lightmapPadding;
};

struct GPUMeshlet
{
  uint32_t vertexOffset;
  uint32_t triangleOffset;
  uint32_t vertexCount;
  uint32_t triangleCount;

  // Culling data
  float3 center;
  float radius;
  float3 coneAxis;
  float coneCutoff;
};
CHECK_STRUCT_ALIGNMENT(GPUMeshlet)

struct GlobalMeshletRef
{
  uint instanceIndex;
  uint localMeshletIndex;
};
CHECK_STRUCT_ALIGNMENT(GlobalMeshletRef)

// How many meshlets the lighting pass drew. The next depth pass draws them
// again. The first three are a VkDrawMeshTasksIndirectCommandEXT.
struct VisibleMeshlets
{
  uint taskGroupsX;
  uint taskGroupsY;
  uint taskGroupsZ;
  uint count;
};
CHECK_STRUCT_ALIGNMENT(VisibleMeshlets)

struct MeshletTopology
{
  BufferView meshlets;
  BufferView meshletVertices;
  BufferView meshletTriangles;
  BufferView pad;
};
CHECK_STRUCT_ALIGNMENT(MeshletTopology)

struct MeshPrimitive
{
  DevicePtr<uint8_t> buffer = {0};
  TriangleMesh triMesh;
  MeshletTopology meshlet;
  uint32_t rawBufferIndex;
  int indexType;
  BoundingBox bbox;
};
CHECK_STRUCT_ALIGNMENT(MeshPrimitive)

struct Instance
{
  float3 translation = float3(0);
  float4 rotation = float4(0, 0, 0, 1);
  float3 scale = float3(1);
  float4x4 transform;
  float3x4 normalMatrix;
  uint32_t materialIndex;
  uint32_t meshIndex;
  MaterialType hit_group;
  uint32_t lightmapTextureIndex = 0;
};
CHECK_STRUCT_ALIGNMENT(Instance)

struct Material
{
  float4 baseColorFactor;

  float3 ior = float3(1.5);
  float3 asymmetry = float3(0.0);
  float3 emission = float3(0);

  float metallicFactor;
  float roughnessFactor;
  float3 sigma_t;
  int baseColorTextureIndex;

  // Checkerboard of the base color and this color
  float3 checkerColor = float3(0.1);
  float checkerScale = 0.0f;  // Squares per UV unit, 0 turns it off

  float alphaCutoff = 0.0f;  // Less alpha is a hole, 0 turns it off

  // Only used by glTF PBR, and not above 0 without a texture
  int normalTextureIndex = -1;
  float normalScale = 1.0f;
  int metallicRoughnessTextureIndex = -1;  // Times the factors above
  uint pad = 0;
};
CHECK_STRUCT_ALIGNMENT(Material)

enum LightType
{
  ePoint = 0,
  eSpot = 1,
  eDirectional = 2,
  eAreaLight = 3,
  eEnvironment = 4
};

struct PunctualLight
{
  float3 position;
  float intensity;
  float3 direction;
  LightType type;
  float3 color;
  float coneAngle;
};

struct PunctualLights
{
  DevicePtr<PunctualLight> lights = {};
  uint lightBufferIndex = -1;
  int numLights = 0;
  float totalPower = 0.0f;
  uint pad = 0;
};
CHECK_STRUCT_ALIGNMENT(PunctualLights)

struct TriangleLight
{
  float3 v0;
  float area;
  float3 v1;
  float invArea;
  float3 v2;
  uint instanceIndex;
  float3 emission;
  uint primitiveIndex;

  float3 normal;
  uint pad;
};
CHECK_STRUCT_ALIGNMENT(TriangleLight)

struct LightAliasEntry
{
  float probability;
  uint alias;
};
CHECK_STRUCT_ALIGNMENT(LightAliasEntry)

struct AreaLight
{
  DevicePtr<TriangleLight> triangles = {};
  uint TriangleLightBufferIndex = -1;
  DevicePtr<float> cdf = {};
  uint cdfBufferIndex = -1;
  uint nTriangles = 0;
  float totalSum = 0;
  DevicePtr<LightAliasEntry> aliasTable = {};
  uint aliasTableBufferIndex = -1;
};

struct EnvmapLight
{
  DevicePtr<float> cdfRows = {};
  int cdfRowsBufferIndex = -1;
  DevicePtr<float> cdfCols = {};
  int cdfColsBufferIndex = -1;

  float rotationAzimuthDegree;
  float4x4 rotation;
  float scale;
  float totalSum;

  uint32_t envTextureIdx = -1;
  uint2 dims;
};
CHECK_STRUCT_ALIGNMENT(EnvmapLight)

struct RenderParams
{
  int nSamples = 1;
  int maxBounces = 16;
  int nBouncesRR = 3;
  uint frameIdx;
  uint misEnabled = 1;
  float lightmapMaxIrradiance = 10.0f;
  uint seed = 0;
};

struct RasterParams
{
  bool wireframe = false;
  float wireframeLineWidth = 1.0f;

  int shadowSamples = 1;
  int bakedIndirectEnabled = 1;
  int environmentSamples = 4;
};

struct SceneResources
{
  Instance* instances;
  MeshPrimitive* meshes;
  Material* materials;
  GlobalMeshletRef* meshletRefs;  // Meshlets of all instances
  VisibleMeshlets* visibleMeshlets;
  GlobalMeshletRef* visibleMeshletRefs;
  uint32_t meshletRefCount;
};

struct Light
{
  int useSky;
  int useEnv;
  float3 backgroundColor;
  PunctualLights punctual;
  float totalSkyPower = 0.0f;
  SkySimpleParameters skySimpleParam;

  AreaLight areaLight;
  EnvmapLight envmapLight;
};
CHECK_STRUCT_ALIGNMENT(Light)

struct SceneInfo
{
  float4x4 viewMatrix;
  float4x4 projMatrix;
  float4x4 viewProjMatrix;
  float4x4 projInvMatrix;
  float4x4 viewInvMatrix;
  float3 cameraPosition;
  float nearZ;
  float4 frustumPlanes[6];

  Light light;
};
CHECK_STRUCT_ALIGNMENT(SceneInfo)

struct PushConstant
{
  int instanceIndex;
  DevicePtr<SceneInfo> sceneInfoAddress;
  DevicePtr<SceneResources> resourcesAddress;
  RenderParams renderParams;
  RasterParams rasterParams;

  uint2 screenResolution;
};

NAMESPACE_SHADERIO_END()
