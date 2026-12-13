#pragma once

#include <tiny_gltf.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "obj_utils.hpp"

namespace scene
{

struct OptimizedPayload
{
  std::vector<uint8_t> rawBuffer;                   // Single GPU buffer
  std::vector<shaderio::MeshPrimitive> primitives;  // Metadata for your engine
};

struct MeshBuildInput
{
  std::vector<uint32_t> indices;
  std::vector<uint8_t> vertexData;
  size_t vertexStride = 0;
  size_t positionOffset = 0;
  bool hasNormals = false;
  bool hasUVs = false;
  bool hasTangents = false;
  bool hasColors = false;
  bool hasLightmapUvs = false;
};

OptimizedPayload buildOptimizedPayload(const MeshBuildInput& mesh);

// Main Entry Point
OptimizedPayload processAndOptimizeGltf(const std::string& name,
                                        const tinygltf::Model& model,
                                        const std::filesystem::path& path);

OptimizedPayload processAndOptimizeObj(const std::string& name,
                                       const std::vector<ObjMesh>& loadedMeshes,
                                       const std::filesystem::path& cachePath);

}  // namespace scene
