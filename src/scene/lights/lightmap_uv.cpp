#include "lightmap_uv.hpp"

#include <xatlas.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

#include "../scene.hpp"

namespace scene
{

namespace
{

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

}  // namespace

/**********************************************************/
LightmapUvMesh
generateLightmapUvs(std::span<const glm::vec3> positions,
                    std::span<const uint32_t> indices, uint32_t resolution,
                    uint32_t padding,
                    const std::function<bool(int, int)>& progress)
/**********************************************************/
{
  if (positions.empty() || indices.empty() || indices.size() % 3 != 0 ||
      positions.size() > std::numeric_limits<uint32_t>::max() ||
      indices.size() > std::numeric_limits<uint32_t>::max())
  {
    throw std::invalid_argument(
        "Lightmap UVs require an indexed triangle mesh");
  }
  if (resolution < 16 || resolution > 8192 || padding >= resolution / 2)
  {
    throw std::invalid_argument("Invalid lightmap atlas resolution or padding");
  }
  for (const glm::vec3& p : positions)
  {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
      throw std::invalid_argument("Lightmap mesh has non-finite positions");
  }
  std::vector<uint32_t> validIndices;
  validIndices.reserve(indices.size());
  size_t skippedDegenerateTriangles = 0;
  for (size_t i = 0; i < indices.size(); i += 3)
  {
    if (indices[i] >= positions.size() || indices[i + 1] >= positions.size() ||
        indices[i + 2] >= positions.size())
      throw std::invalid_argument("Lightmap mesh index is out of range");

    const glm::dvec3 a(positions[indices[i]]);
    const glm::dvec3 b(positions[indices[i + 1]]);
    const glm::dvec3 c(positions[indices[i + 2]]);
    const glm::dvec3 cross = glm::cross(b - a, c - a);
    if (glm::dot(cross, cross) == 0.0)
    {
      ++skippedDegenerateTriangles;
      continue;
    }
    validIndices.insert(validIndices.end(), indices.begin() + i,
                        indices.begin() + i + 3);
  }
  if (validIndices.empty())
    throw std::invalid_argument(
        "Lightmap UV generation found only degenerate triangles (" +
        std::to_string(skippedDegenerateTriangles) + " skipped)");

  struct ProgressContext
  {
    const std::function<bool(int, int)>* callback;
  } progressContext{&progress};
  std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> atlas(
      xatlas::Create(), &xatlas::Destroy);
  if (!atlas)
    throw std::runtime_error("Failed to create a lightmap atlas");

  if (progress)
    xatlas::SetProgressCallback(
        atlas.get(),
        [](xatlas::ProgressCategory category, int percent, void* data)
        {
          return (*static_cast<ProgressContext*>(data)->callback)(
              static_cast<int>(category), percent);
        },
        &progressContext);

  xatlas::MeshDecl mesh;
  mesh.vertexPositionData = positions.data();
  mesh.vertexCount = static_cast<uint32_t>(positions.size());
  mesh.vertexPositionStride = sizeof(glm::vec3);
  mesh.indexData = validIndices.data();
  mesh.indexCount = static_cast<uint32_t>(validIndices.size());
  mesh.indexFormat = xatlas::IndexFormat::UInt32;

  const xatlas::AddMeshError error = xatlas::AddMesh(atlas.get(), mesh);
  if (error != xatlas::AddMeshError::Success)
    throw std::runtime_error(std::string("Failed to add lightmap mesh: ") +
                             xatlas::StringForEnum(error));

  xatlas::PackOptions pack;
  pack.resolution = resolution;
  pack.padding = padding;
  xatlas::Generate(atlas.get(), {}, pack);

  if (atlas->meshCount != 1 || atlas->atlasCount != 1 || atlas->width == 0 ||
      atlas->height == 0 ||
      atlas->meshes[0].indexCount != validIndices.size())
    throw std::runtime_error(
        "Failed to pack lightmap mesh into a single atlas");

  const xatlas::Mesh& result = atlas->meshes[0];
  LightmapUvMesh output;
  output.width = atlas->width;
  output.height = atlas->height;
  output.skippedDegenerateTriangles = skippedDegenerateTriangles;
  output.vertices.reserve(result.vertexCount);
  for (uint32_t i = 0; i < result.vertexCount; ++i)
  {
    const xatlas::Vertex& v = result.vertexArray[i];
    if (v.atlasIndex != 0 || v.chartIndex < 0 || v.xref >= positions.size() ||
        !std::isfinite(v.uv[0]) || !std::isfinite(v.uv[1]))
      throw std::runtime_error("Lightmap atlas contains an unassigned vertex");

    output.vertices.push_back(
        {{v.uv[0] / float(atlas->width), v.uv[1] / float(atlas->height)},
         v.xref,
         static_cast<uint32_t>(v.chartIndex)});
  }
  output.indices.assign(result.indexArray,
                        result.indexArray + result.indexCount);
  return output;
}

/**********************************************************/
LightmapGeometry readLightmapGeometry(const Scene& scene, uint32_t meshIndex)
/**********************************************************/
{
  if (meshIndex >= scene.meshes.size())
    throw std::invalid_argument("Lightmap mesh index is out of range");

  const shaderio::MeshPrimitive& mesh = scene.meshes[meshIndex];
  if (mesh.rawBufferIndex >= scene.meshData.size())
    throw std::invalid_argument("Lightmap mesh buffer is missing");
  const auto& data = scene.meshData[mesh.rawBufferIndex];

  if (mesh.triMesh.positions.count)
    readElement<glm::vec3>(data, mesh.triMesh.positions,
                           mesh.triMesh.positions.count - 1);
  LightmapGeometry geometry;
  geometry.positions.reserve(mesh.triMesh.positions.count);
  for (uint32_t i = 0; i < mesh.triMesh.positions.count; ++i)
    geometry.positions.push_back(
        readElement<glm::vec3>(data, mesh.triMesh.positions, i));

  if (mesh.triMesh.normals.count)
  {
    if (mesh.triMesh.normals.count != mesh.triMesh.positions.count)
      throw std::invalid_argument("Lightmap mesh has mismatched normal count");
    readElement<glm::vec3>(data, mesh.triMesh.normals,
                           mesh.triMesh.normals.count - 1);
    geometry.normals.reserve(mesh.triMesh.normals.count);
    for (uint32_t i = 0; i < mesh.triMesh.normals.count; ++i)
      geometry.normals.push_back(
          readElement<glm::vec3>(data, mesh.triMesh.normals, i));
  }

  auto readIndex = [&](uint32_t i) -> uint32_t
  {
    switch (mesh.indexType)
    {
      case IndexType16:
        return readElement<uint16_t>(data, mesh.triMesh.indices, i);
      case IndexType32:
        return readElement<uint32_t>(data, mesh.triMesh.indices, i);
      case IndexType8:
        return readElement<uint8_t>(data, mesh.triMesh.indices, i);
      default:
        throw std::invalid_argument("Unsupported lightmap mesh index type");
    }
  };
  if (mesh.triMesh.indices.count)
    readIndex(mesh.triMesh.indices.count - 1);
  geometry.indices.reserve(mesh.triMesh.indices.count);
  for (uint32_t i = 0; i < mesh.triMesh.indices.count; ++i)
    geometry.indices.push_back(readIndex(i));
  return geometry;
}

/**********************************************************/
LightmapUvMesh generateLightmapUvs(const Scene& scene, uint32_t meshIndex,
                                   uint32_t resolution, uint32_t padding)
/**********************************************************/
{
  const LightmapGeometry geometry = readLightmapGeometry(scene, meshIndex);
  return generateLightmapUvs(geometry.positions, geometry.indices, resolution,
                             padding);
}

}  // namespace scene
