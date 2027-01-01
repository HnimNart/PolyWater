#pragma once

#include <algorithm>
#include <vector>

#include <backend/interfaces/rhi_definitions.hpp>

#include "shaders/shared/structs.h"

namespace scene
{

struct Scene
{
  std::vector<std::vector<uint8_t>> meshData{};
  std::vector<shaderio::MeshPrimitive> meshes{};  // All meshes in the scene
  std::vector<shaderio::Instance> instances;      // All instances in the scene
  std::vector<shaderio::Material> materials;      // All materials in the scene
  std::vector<shaderio::PunctualLight> punctualLights;  // At most MAX_LIGHTS
  shaderio::SceneInfo sceneInfo;                        // Camera, lights etc.

  // Misc
  float radius = 100.0f;                            // Scene Radius
  float crossSectionArea = M_PI * radius * radius;  //

  /**********************************************************/
  [[nodiscard]] bool isCutout(const shaderio::Instance& instance) const
  /**********************************************************/
  {
    return instance.materialIndex < materials.size() &&
           materials[instance.materialIndex].alphaCutoff > 0.0f;
  }

  /**********************************************************/
  [[nodiscard]] bool hasCutout() const
  /**********************************************************/
  {
    return std::any_of(instances.begin(), instances.end(),
                       [this](const shaderio::Instance& instance)
                       { return isCutout(instance); });
  }
};

/**********************************************************/
template <typename T>
inline T getAttribute(const shaderio::MeshPrimitive& mesh,
                      const uint8_t* buffer, uint32_t vertexID)
/**********************************************************/
{
  const auto& view = mesh.triMesh.positions;
  uint32_t stride = view.byteStride == 0 ? sizeof(T) : view.byteStride;
  const uint8_t* ptr = buffer + view.offset + (vertexID * stride);
  return *reinterpret_cast<const T*>(ptr);
}

/**********************************************************/
inline glm::uvec3 getTriangleIndices(const shaderio::MeshPrimitive& mesh,
                                     const uint8_t* buffer,
                                     uint32_t primitiveID)
/**********************************************************/
{
  const auto& view = mesh.triMesh.indices;
  bool is32Bit = (mesh.indexType == IndexType32);
  uint32_t elementSize = is32Bit ? 4 : 2;
  uint32_t stride = view.byteStride == 0 ? elementSize : view.byteStride;
  const uint8_t* ptr = buffer + view.offset + (primitiveID * 3 * stride);

  if (is32Bit)
  {
    const uint32_t* iPtr = reinterpret_cast<const uint32_t*>(ptr);
    if (view.byteStride == 0 || view.byteStride == 4)
    {
      return glm::uvec3(iPtr[0], iPtr[1], iPtr[2]);
    }
    else
    {
      return glm::uvec3(*reinterpret_cast<const uint32_t*>(ptr + 0 * stride),
                        *reinterpret_cast<const uint32_t*>(ptr + 1 * stride),
                        *reinterpret_cast<const uint32_t*>(ptr + 2 * stride));
    }
  }
  else
  {
    const uint16_t* iPtr = reinterpret_cast<const uint16_t*>(ptr);
    if (view.byteStride == 0 || view.byteStride == 2)
    {
      return glm::uvec3(iPtr[0], iPtr[1], iPtr[2]);
    }
    else
    {
      return glm::uvec3(*reinterpret_cast<const uint16_t*>(ptr + 0 * stride),
                        *reinterpret_cast<const uint16_t*>(ptr + 1 * stride),
                        *reinterpret_cast<const uint16_t*>(ptr + 2 * stride));
    }
  }
}

/**********************************************************/
template <typename T>
T readElement(const std::vector<uint8_t>& data,
              const shaderio::BufferView& view, uint32_t index)
/**********************************************************/
{
  const size_t stride = view.byteStride == 0 ? sizeof(T) : view.byteStride;
  const size_t offset = view.offset;
  if (index >= view.count || stride < sizeof(T) || offset > data.size() ||
      data.size() - offset < sizeof(T) ||
      index > (data.size() - offset - sizeof(T)) / stride)
    throw std::invalid_argument("Lightmap mesh buffer view is out of bounds");

  T value;
  std::memcpy(&value, data.data() + offset + size_t(index) * stride, sizeof(T));
  return value;
}

}  // namespace scene
