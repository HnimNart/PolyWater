#pragma once

#include <tiny_gltf.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "shaders/shared/structs.h"

namespace scene
{

// Images inside a model have the path "<model file>#image<index>"
struct EmbeddedImage
{
  std::string modelFile;
  size_t index = 0;

  [[nodiscard]] std::string path() const;
  // Empty if this is the path of an image file
  static std::optional<EmbeddedImage> fromPath(const std::string& path);
};

struct GltfMaterial
{
  std::string name;
  shaderio::Material data{};  // Without the texture indices
  // Paths, or empty
  std::string baseColorTexture;
  std::string normalTexture;
  std::string metallicRoughnessTexture;
};

struct GltfInstance
{
  std::string name;
  size_t meshIndex = 0;  // In model.meshes
  glm::vec3 translation{0.0f};
  glm::vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
  glm::vec3 scale{1.0f};
};

struct GltfContents
{
  // In the order of the model. The last one is for primitives without a
  // material, if there are any.
  std::vector<GltfMaterial> materials;
  std::vector<GltfInstance> instances;  // Of the default scene
};

/**
 * @brief Reads the materials and the placement of the meshes of a model.
 *
 * Logs one warning for each kind of thing that is not supported.
 */
GltfContents readGltfContents(const tinygltf::Model& model,
                              const std::filesystem::path& filename);

}  // namespace scene
