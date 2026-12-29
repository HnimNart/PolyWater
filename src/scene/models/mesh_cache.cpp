#include "mesh_cache.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <type_traits>

#include "core/hash.hpp"
#include "core/logger.hpp"
#include "optimizer.hpp"

namespace
{

using scene::MeshletData;
using TempMesh = scene::MeshBuildInput;

// "PWMC". Files from before the header existed start with a value below 16.
constexpr uint32_t kMeshCacheMagic = 0x434D5750;
// Increase this when the file layout or the mesh processing changes.
constexpr uint32_t kMeshCacheVersion = 2;

// The source stamps, vertex data, indices, meshlets, meshlet vertices and
// meshlet triangles follow the header in this order, without padding.
struct MeshCacheHeader
{
  uint32_t magic = kMeshCacheMagic;
  uint32_t version = kMeshCacheVersion;
  uint32_t meshletSize = sizeof(shaderio::GPUMeshlet);
  uint32_t maxVertices = scene::kMaxMeshletVertices;
  uint32_t maxTriangles = scene::kMaxMeshletTriangles;
  float coneWeight = scene::kMeshletConeWeight;
  uint32_t flags = 0;
  uint32_t vertexStride = 0;
  uint32_t positionOffset = 0;
  uint32_t vertexCount = 0;
  uint32_t indexCount = 0;
  uint32_t meshletCount = 0;
  uint32_t meshletVertexCount = 0;
  uint32_t meshletTriangleBytes = 0;
  uint32_t sourceCount = 0;
  uint32_t reserved = 0;
  uint64_t checksum = 0;  // Of this header with a zero checksum, and the data
};
static_assert(sizeof(MeshCacheHeader) == 72);
static_assert(std::is_trivially_copyable_v<MeshCacheHeader>);
static_assert(std::is_trivially_copyable_v<shaderio::GPUMeshlet>);
static_assert(std::is_trivially_copyable_v<scene::SourceStamp>);

/**********************************************************/
uint64_t meshCacheChecksum(MeshCacheHeader header,
                           std::span<const scene::SourceStamp> sources,
                           const TempMesh& tm, const MeshletData& mData)
/**********************************************************/
{
  header.checksum = 0;
  core::ContentHash hash;
  hash.add(&header, sizeof(header));
  hash.add(sources.data(), sources.size_bytes());
  hash.add(tm.vertexData.data(), tm.vertexData.size());
  hash.add(tm.indices.data(), tm.indices.size() * sizeof(uint32_t));
  hash.add(mData.meshlets.data(),
           mData.meshlets.size() * sizeof(shaderio::GPUMeshlet));
  hash.add(mData.meshletVertices.data(),
           mData.meshletVertices.size() * sizeof(uint32_t));
  hash.add(mData.meshletTriangles.data(), mData.meshletTriangles.size());
  return hash.low();
}

}  // namespace

namespace scene
{

/**********************************************************/
SourceStamp stampSourceFile(const std::filesystem::path& path)
/**********************************************************/
{
  std::error_code sizeError, timeError;
  const uint64_t size = std::filesystem::file_size(path, sizeError);
  const auto modified = std::filesystem::last_write_time(path, timeError);
  if (sizeError || timeError)
    return {.size = kUnknownFileSize, .modified = 0};
  return {.size = size,
          .modified = static_cast<int64_t>(
              std::chrono::duration_cast<std::chrono::nanoseconds>(
                  modified.time_since_epoch())
                  .count())};
}

/**********************************************************/
bool loadMeshCache(const std::filesystem::path& filepath,
                   std::span<const SourceStamp> sources, MeshBuildInput& tm,
                   MeshletData& mData)
/**********************************************************/
{
  std::ifstream file(filepath, std::ios::binary);
  if (!file.is_open())
    return false;

  std::error_code ec;
  uint64_t remaining = std::filesystem::file_size(filepath, ec);
  if (ec || remaining < sizeof(MeshCacheHeader))
    return false;
  remaining -= sizeof(MeshCacheHeader);

  MeshCacheHeader header;
  if (!file.read(reinterpret_cast<char*>(&header), sizeof(header)))
    return false;

  const MeshCacheHeader expected;
  if (header.magic != expected.magic || header.version != expected.version ||
      header.meshletSize != expected.meshletSize ||
      header.maxVertices != expected.maxVertices ||
      header.maxTriangles != expected.maxTriangles ||
      header.coneWeight != expected.coneWeight ||
      header.sourceCount != sources.size())
    return false;

  // The arrays must fill the rest of the file exactly. Check that before
  // allocating anything. A product of two 32-bit values fits into 64 bits.
  auto takeBytes = [&remaining](uint32_t count, uint32_t elementSize)
  {
    const uint64_t bytes = uint64_t(count) * elementSize;
    if (bytes > remaining)
      return false;
    remaining -= bytes;
    return true;
  };
  if (header.vertexStride == 0 ||
      !takeBytes(header.sourceCount, sizeof(SourceStamp)) ||
      !takeBytes(header.vertexCount, header.vertexStride) ||
      !takeBytes(header.indexCount, sizeof(uint32_t)) ||
      !takeBytes(header.meshletCount, sizeof(shaderio::GPUMeshlet)) ||
      !takeBytes(header.meshletVertexCount, sizeof(uint32_t)) ||
      !takeBytes(header.meshletTriangleBytes, sizeof(uint8_t)) ||
      remaining != 0)
    return false;

  auto readArray = [&file](auto& array, size_t count)
  {
    array.resize(count);
    file.read(reinterpret_cast<char*>(array.data()),
              static_cast<std::streamsize>(count * sizeof(array[0])));
    return file.good();
  };
  std::vector<SourceStamp> cachedSources;
  if (!readArray(cachedSources, header.sourceCount) ||
      !std::ranges::equal(cachedSources, sources))
    return false;

  MeshBuildInput mesh;
  mesh.hasNormals = (header.flags & 1) != 0;
  mesh.hasUVs = (header.flags & 2) != 0;
  mesh.hasTangents = (header.flags & 4) != 0;
  mesh.hasColors = (header.flags & 8) != 0;
  mesh.vertexStride = header.vertexStride;
  mesh.positionOffset = header.positionOffset;

  MeshletData meshlets;
  if (!readArray(mesh.vertexData,
                 size_t(header.vertexCount) * header.vertexStride) ||
      !readArray(mesh.indices, header.indexCount) ||
      !readArray(meshlets.meshlets, header.meshletCount) ||
      !readArray(meshlets.meshletVertices, header.meshletVertexCount) ||
      !readArray(meshlets.meshletTriangles, header.meshletTriangleBytes))
    return false;

  if (header.checksum != meshCacheChecksum(header, sources, mesh, meshlets))
    return false;

  tm = std::move(mesh);
  mData = std::move(meshlets);
  LOGD("Loaded cached mesh %s (Vertices %zu - Indices %zu - Meshlets %zu)\n",
       filepath.filename().string().c_str(), size_t(header.vertexCount),
       tm.indices.size(), mData.meshlets.size());
  return true;
}

/**********************************************************/
void saveMeshCache(const std::filesystem::path& filepath,
                   std::span<const SourceStamp> sources,
                   const MeshBuildInput& tm, const MeshletData& mData)
/**********************************************************/
{
  std::error_code ec;
  if (filepath.has_parent_path())
  {
    std::filesystem::create_directories(filepath.parent_path(), ec);
    if (ec)
    {
      LOGE("Failed to create cache directory: %s\n", ec.message().c_str());
      return;
    }
  }

  MeshCacheHeader header;
  header.flags = (tm.hasNormals ? 1 : 0) | (tm.hasUVs ? 2 : 0) |
                 (tm.hasTangents ? 4 : 0) | (tm.hasColors ? 8 : 0);
  header.vertexStride = static_cast<uint32_t>(tm.vertexStride);
  header.positionOffset = static_cast<uint32_t>(tm.positionOffset);
  header.vertexCount =
      static_cast<uint32_t>(tm.vertexData.size() / tm.vertexStride);
  header.indexCount = static_cast<uint32_t>(tm.indices.size());
  header.meshletCount = static_cast<uint32_t>(mData.meshlets.size());
  header.meshletVertexCount =
      static_cast<uint32_t>(mData.meshletVertices.size());
  header.meshletTriangleBytes =
      static_cast<uint32_t>(mData.meshletTriangles.size());
  header.sourceCount = static_cast<uint32_t>(sources.size());
  header.checksum = meshCacheChecksum(header, sources, tm, mData);

  // Write to a temporary file first, so that an interrupted save never leaves a
  // broken file under the final name.
  std::filesystem::path temporary = filepath;
  temporary += ".tmp-" + std::to_string(std::random_device{}());

  std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
  auto writeArray = [&file](const auto& array)
  {
    file.write(reinterpret_cast<const char*>(array.data()),
               static_cast<std::streamsize>(array.size() * sizeof(array[0])));
  };
  file.write(reinterpret_cast<const char*>(&header), sizeof(header));
  writeArray(sources);
  writeArray(tm.vertexData);
  writeArray(tm.indices);
  writeArray(mData.meshlets);
  writeArray(mData.meshletVertices);
  writeArray(mData.meshletTriangles);
  file.close();

  const bool written = !file.fail();
  if (written)
    std::filesystem::rename(temporary, filepath, ec);
  if (!written || ec)
  {
    LOGE("Failed to write cache file: %s\n", filepath.string().c_str());
    std::filesystem::remove(temporary, ec);
  }
}

}  // namespace scene
