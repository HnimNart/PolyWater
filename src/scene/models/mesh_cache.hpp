#pragma once

#include <cstdint>
#include <filesystem>
#include <limits>
#include <span>
#include <vector>

#include "shaders/shared/structs.h"

namespace scene
{

// Forward declarations
struct MeshBuildInput;

struct MeshletData
{
  std::vector<shaderio::GPUMeshlet> meshlets;
  std::vector<uint32_t>
      meshletVertices;  // Maps meshlet local vertices to global Vertex Buffer
  std::vector<uint8_t>
      meshletTriangles;  // Local indices (0-63) forming triangles
};

// Limits for buildMeshlets(). Cached meshlets built with other limits are
// stale.
inline constexpr uint32_t kMaxMeshletVertices = 64;
inline constexpr uint32_t kMaxMeshletTriangles = 124;
inline constexpr float kMeshletConeWeight = 0.0f;

// Size in the stamp of a file whose state cannot be read
inline constexpr uint64_t kUnknownFileSize =
    std::numeric_limits<uint64_t>::max();

// State of a file that a model was loaded from. The model cache is only used
// while the stamps of all source files stay the same.
struct SourceStamp
{
  uint64_t size = 0;
  int64_t modified = 0;  // Nanoseconds in the clock of the file system

  bool operator==(const SourceStamp&) const = default;
};

// Take the stamp before reading the file. Otherwise, a change in between would
// go unnoticed.
[[nodiscard]] SourceStamp stampSourceFile(const std::filesystem::path& path);

// Returns false and leaves the outputs alone if there is no file, or if it is
// truncated, corrupt or built from other source files.
[[nodiscard]] bool loadMeshCache(const std::filesystem::path& filepath,
                                 std::span<const SourceStamp> sources,
                                 MeshBuildInput& tm, MeshletData& mData);

void saveMeshCache(const std::filesystem::path& filepath,
                   std::span<const SourceStamp> sources,
                   const MeshBuildInput& tm, const MeshletData& mData);

}  // namespace scene
