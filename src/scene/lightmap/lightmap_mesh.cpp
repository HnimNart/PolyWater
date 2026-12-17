#include "lightmap_mesh.hpp"

#include <limits>
#include <stdexcept>

#include "lightmap_uv.hpp"

namespace scene
{

/**********************************************************/
OptimizedPayload buildLightmapMesh(
    const std::vector<shaderio::MeshPrimitive>& meshes,
    const std::vector<std::vector<uint8_t>>& meshData, uint32_t meshIndex,
    const LightmapUvMesh& lightmap)
/**********************************************************/
{
  if (meshIndex >= meshes.size() || lightmap.vertices.empty() ||
      lightmap.indices.empty() || lightmap.indices.size() % 3 != 0)
    throw std::invalid_argument("Invalid lightmap mesh");

  const shaderio::MeshPrimitive& source = meshes[meshIndex];
  if (source.rawBufferIndex >= meshData.size())
    throw std::invalid_argument("Lightmap source mesh buffer is missing");
  const auto& data = meshData[source.rawBufferIndex];

  MeshBuildInput tm;
  tm.hasNormals = source.triMesh.normals.count != 0;
  tm.hasUVs = source.triMesh.texCoords.count != 0;
  tm.hasTangents = source.triMesh.tangents.count != 0;
  tm.hasColors = source.triMesh.colorVert.count != 0;
  tm.hasLightmapUvs = true;
  tm.vertexStride = sizeof(glm::vec3) + sizeof(glm::vec2) +
                    (tm.hasNormals ? sizeof(glm::vec3) : 0) +
                    (tm.hasUVs ? sizeof(glm::vec2) : 0) +
                    (tm.hasTangents ? sizeof(glm::vec4) : 0) +
                    (tm.hasColors ? sizeof(glm::vec4) : 0);
  if (lightmap.vertices.size() >
      std::numeric_limits<uint32_t>::max() / tm.vertexStride)
    throw std::invalid_argument("Lightmap mesh is too large");
  tm.vertexData.reserve(lightmap.vertices.size() * tm.vertexStride);

  auto append =
      [&](const shaderio::BufferView& view, uint32_t vertex, size_t size)
  {
    const size_t stride = view.byteStride ? view.byteStride : size;
    const size_t offset = view.offset;
    if (vertex >= view.count || stride < size || offset > data.size() ||
        data.size() - offset < size ||
        vertex > (data.size() - offset - size) / stride)
      throw std::invalid_argument("Lightmap source attribute is out of bounds");
    const auto* begin = data.data() + offset + size_t(vertex) * stride;
    tm.vertexData.insert(tm.vertexData.end(), begin, begin + size);
  };
  for (const LightmapUvVertex& vertex : lightmap.vertices)
  {
    append(source.triMesh.positions, vertex.sourceVertex, sizeof(glm::vec3));
    if (tm.hasNormals)
      append(source.triMesh.normals, vertex.sourceVertex, sizeof(glm::vec3));
    if (tm.hasUVs)
      append(source.triMesh.texCoords, vertex.sourceVertex, sizeof(glm::vec2));
    if (tm.hasTangents)
      append(source.triMesh.tangents, vertex.sourceVertex, sizeof(glm::vec4));
    if (tm.hasColors)
      append(source.triMesh.colorVert, vertex.sourceVertex, sizeof(glm::vec4));
    const auto* uv = reinterpret_cast<const uint8_t*>(&vertex.uv);
    tm.vertexData.insert(tm.vertexData.end(), uv, uv + sizeof(glm::vec2));
  }
  for (uint32_t index : lightmap.indices)
    if (index >= lightmap.vertices.size())
      throw std::invalid_argument("Lightmap index is out of range");
  tm.indices = lightmap.indices;

  return buildOptimizedPayload(tm);
}

}  // namespace scene
