#ifndef VERTEX_FETCH_H_SLANG
#define VERTEX_FETCH_H_SLANG 1

#include "include/core/surface_maps.h.slang"

/**********************************************************/
float3 loadNormal(DevicePtr<uint8_t> buffer, BufferView view, uint index)
/**********************************************************/
{
  uint stride = view.byteStride == 0 ? sizeof(float3) : view.byteStride;
  Ptr<float3> ptr = (Ptr<float3>) buffer.at(view.offset + index * stride);
  return ptr[0];
}

/**********************************************************/
float3 getTriangleNormal(DevicePtr<uint8_t> buffer, BufferView view,
                         uint3 indices, float3 barycentrics)
/**********************************************************/
{
  if (view.count == 0)
    return float3(1);

  float3 n0 = loadNormal(buffer, view, indices.x);
  float3 n1 = loadNormal(buffer, view, indices.y);
  float3 n2 = loadNormal(buffer, view, indices.z);
  return barycentrics.x * n0 + barycentrics.y * n1 + barycentrics.z * n2;
}

/**********************************************************/
__generic<T : IFloat> T getAttribute(DevicePtr<uint8_t> dataBufferAddress,
                                     BufferView bufferView, uint attributeIndex)
/**********************************************************/
{
  if (bufferView.count > 0)
  {
    // glTF spec: if byteStride is 0, data is tightly packed
    uint actualStride =
        bufferView.byteStride == 0 ? sizeof(T) : bufferView.byteStride;

    Ptr<T> ptr = (Ptr<T>) dataBufferAddress.at(bufferView.offset +
                                               attributeIndex * actualStride);
    return ptr[0];
  }

  return T(1);
}

/**********************************************************/
__generic<T> int3 getTriangleIndices(DevicePtr<uint8_t> dataBufferAddress,
                                     const TriangleMesh mesh, int primitiveID,
                                     int indexType)
/**********************************************************/
{
  // 0 == VK_INDEX_TYPE_UINT16, 1 == VK_INDEX_TYPE_UINT32
  if (indexType == 0) {
    Ptr<int16_t3> indices = dataBufferAddress.at<int16_t3>(mesh.indices.offset);
    return indices[primitiveID];
  } else if (indexType == 1) {
    Ptr<int3> indices = dataBufferAddress.at<int3>(mesh.indices.offset);
    return indices[primitiveID];
  }

  return int3(-1);
}

/**********************************************************/
__generic<T : IFloat>
    T getTriangleAttribute(DevicePtr<uint8_t> dataBufferAddress,
                           BufferView bufferView, uint3 attributeIndex,
                           float3 barycentrics)
/**********************************************************/
{
  T attr0 = getAttribute<T>(dataBufferAddress, bufferView, attributeIndex.x);
  T attr1 = getAttribute<T>(dataBufferAddress, bufferView, attributeIndex.y);
  T attr2 = getAttribute<T>(dataBufferAddress, bufferView, attributeIndex.z);

  return T(barycentrics.x) * attr0 + T(barycentrics.y) * attr1 +
         T(barycentrics.z) * attr2;
}

/**********************************************************/
GPUMeshlet getMeshlet(DevicePtr<uint8_t> dataBufferAddress,
                      BufferView bufferView, uint meshletIndex)
/**********************************************************/
{
  Ptr<GPUMeshlet> ptr = (Ptr<GPUMeshlet>)dataBufferAddress.at(
      bufferView.offset + meshletIndex * bufferView.byteStride);
  return ptr[0];
}

/**********************************************************/
uint getMeshletVertex(DevicePtr<uint8_t> dataBufferAddress,
                      BufferView bufferView, uint elementIndex)
/**********************************************************/
{
  Ptr<uint> ptr = dataBufferAddress.at<uint>(
      bufferView.offset + elementIndex * bufferView.byteStride);
  return *ptr;
}

/**********************************************************/
uint8_t getMeshletTriangle(DevicePtr<uint8_t> dataBufferAddress,
                           BufferView bufferView, uint elementIndex)
/**********************************************************/
{
  Ptr<uint8_t> ptr = dataBufferAddress.at(bufferView.offset + elementIndex);
  return ptr[0];
}

struct HitState
{
  Instance instance;
  MeshPrimitive mesh;
  Material material;
};

struct HitGeometry
{
  float3 pos;
  float3 normal;
  float2 uv;
  float3 worldPos;
  float3 worldNormal;
  float4 worldTangent;
  float3 viewDir;
};

/**********************************************************/
HitState getHitState(uint instanceIndex)
/**********************************************************/
{
  HitState s;

  Ptr<SceneResources> resources = pushConst.resourcesAddress.get();
  s.instance = resources->instances[instanceIndex];
  s.mesh = resources->meshes[s.instance.meshIndex];
  s.material = resources->materials[s.instance.materialIndex];
  return s;
}

HitState getHitState()
{
  return getHitState(InstanceIndex());
}

enum FETCH
{
  POSITION = 1 << 0,
  NORMAL = 1 << 1,
  UV = 1 << 2,
  WORLD_POS = 1 << 3,
  WORLD_NORMAL = 1 << 4,
  VIEW_DIR = 1 << 5,
  WORLD_TANGENT = 1 << 6,  // Needs WORLD_NORMAL
  ALL = (1 << 7) - 1,
};

/**********************************************************/
float4 getTriangleTangent(MeshPrimitive mesh, float4x4 transform, uint3 indices,
                          float3 barycentrics, float3 worldNormal)
/**********************************************************/
{
  if (mesh.triMesh.tangents.count > 0)
    return tangentToWorld(
        getTriangleAttribute<float4>(mesh.buffer, mesh.triMesh.tangents,
                                     indices, barycentrics),
        transform);

  float3 p0 =
      getAttribute<float3>(mesh.buffer, mesh.triMesh.positions, indices.x);
  float3 p1 =
      getAttribute<float3>(mesh.buffer, mesh.triMesh.positions, indices.y);
  float3 p2 =
      getAttribute<float3>(mesh.buffer, mesh.triMesh.positions, indices.z);
  float2 uv0 =
      getAttribute<float2>(mesh.buffer, mesh.triMesh.texCoords, indices.x);
  float2 uv1 =
      getAttribute<float2>(mesh.buffer, mesh.triMesh.texCoords, indices.y);
  float2 uv2 =
      getAttribute<float2>(mesh.buffer, mesh.triMesh.texCoords, indices.z);
  float3x3 linear = float3x3(transform);
  return tangentFromUvs(worldNormal, mul(p1 - p0, linear),
                        mul(p2 - p0, linear), uv1 - uv0, uv2 - uv0);
}

/**********************************************************/
HitGeometry getHitGeometry(HitState state,
                           BuiltInTriangleIntersectionAttributes attr,
                           uint fetchMask = (uint) FETCH::ALL)
/**********************************************************/
{
  HitGeometry s = {};
  MeshPrimitive mesh = state.mesh;

  float3 barycentrics = float3(1.0 - attr.barycentrics.x - attr.barycentrics.y,
                               attr.barycentrics.x, attr.barycentrics.y);

  // World normals require an interpolated object-space normal.
  if ((fetchMask & (uint(FETCH::POSITION) | uint(FETCH::NORMAL) |
                    uint(FETCH::UV) | uint(FETCH::WORLD_NORMAL) |
                    uint(FETCH::WORLD_TANGENT))) != 0)
  {
    int3 indices = getTriangleIndices<int3>(mesh.buffer, mesh.triMesh,
                                            PrimitiveIndex(), mesh.indexType);

    if ((fetchMask & uint(FETCH::POSITION)) != 0)
      s.pos = getTriangleAttribute<float3>(mesh.buffer, mesh.triMesh.positions,
                                           indices, barycentrics);

    if ((fetchMask & (uint(FETCH::NORMAL) | uint(FETCH::WORLD_NORMAL))) != 0)
      s.normal = getTriangleNormal(mesh.buffer, mesh.triMesh.normals, indices,
                                   barycentrics);

    if ((fetchMask & uint(FETCH::UV)) != 0)
      s.uv = getTriangleAttribute<float2>(mesh.buffer, mesh.triMesh.texCoords,
                                          indices, barycentrics);

    if ((fetchMask & uint(FETCH::WORLD_TANGENT)) != 0)
      s.worldTangent = getTriangleTangent(
          mesh, state.instance.transform, indices, barycentrics,
          normalize(mul(WorldToObject4x3(), s.normal).xyz));
  }

  if ((fetchMask & uint(FETCH::WORLD_POS)) != 0)
    s.worldPos = WorldRayOrigin() + RayTCurrent() * WorldRayDirection();

  if ((fetchMask & uint(FETCH::WORLD_NORMAL)) != 0)
    s.worldNormal = normalize(mul(WorldToObject4x3(), s.normal).xyz);

  if ((fetchMask & uint(FETCH::VIEW_DIR)) != 0)
    s.viewDir = -WorldRayDirection();

  return s;
}

#endif
