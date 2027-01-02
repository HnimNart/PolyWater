#pragma once

#include <set>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "shaders/shared/structs.h"

// Lightweight structs to hold Scene data temporarily

namespace scene
{

struct DataMesh
{
  std::string name;
  std::string path;
  // Also adds the materials, textures and instances of a glTF model
  bool importGltf = false;
};

struct DataTexture
{
  std::string name;
  std::string path;
};

struct DataMaterial
{
  std::string name;
  glm::vec4 baseColor{1.0f};
  float metallic{1.0f};
  float roughness{1.0f};
  glm::vec3 emission{0.0f};
  glm::vec3 ior{1.5f};
  std::string textureId = "";  // name of texture
  glm::vec3 checkerColor{0.1f};
  float checkerScale{0.0f};  // Squares per UV unit, 0 is no checkerboard
  float alphaCutoff{0.0f};   // Less alpha is a hole, 0 is no cutout
  // Only used by volumetric materials
  glm::vec3 extinction{0.0f};
  glm::vec3 asymmetry{0.0f};
  // Names of textures, only used by glTF materials
  std::string normalTextureId = "";
  float normalScale{1.0f};
  std::string metallicRoughnessTextureId = "";
  // JSON keys that the file has. An imported material keeps its other values.
  std::set<std::string> givenKeys;
};

struct DataInstance
{
  std::string name;
  std::string meshId = "";  // name of mesh
  std::string materialId = "";
  glm::vec3 translation{0.0f};
  glm::vec3 scale{1.0f};
  glm::vec3 rotation{0.0f};
  MaterialType hitGroup = MaterialType::eDieletrics;
  std::set<std::string> givenKeys;  // As for materials, also of the transform
};

struct DataLight
{
  shaderio::LightType type;
  glm::vec3 position;
  glm::vec3 color;
  float intensity;
  glm::vec3 direction{0.0f};  // Not used by point lights
  float coneAngle{0.0f};      // Radians, only used by spot lights
};

struct DataEnvmap
{
  std::string path;
  float scale = 1.0f;
  float rotation = 0.0f;
  bool useEnvMap = false;
};

struct DataCamera
{
  glm::vec3 eye, center, up;
  glm::vec2 clip;
};

// --------------------------------------------------------
// The Intermediate Representation
// --------------------------------------------------------
struct SceneDefinition
{
  // Assets to be loaded (files)
  std::vector<DataMesh> meshPaths;
  std::vector<DataTexture> texturePaths;
  std::vector<std::string> removedMeshes;  // Names of meshes in these files

  // Definitions
  std::vector<DataMaterial> materials;
  std::vector<DataInstance> instances;
  // Set in saved scenes. OBJ files otherwise add an instance for each mesh.
  bool instancesComplete = false;
  std::vector<DataLight> lights;

  // Scene Globals
  DataEnvmap envmap;
  DataCamera camera;
  glm::vec3 backgroundColor{0.0f};
  bool useSky = false;
  shaderio::SkySimpleParameters sky;

  void clear();

  int addMesh(const std::string& name, const std::string& path);
  int addTexture(const std::string& name, const std::string& path);

  void dump() const;
};

}  // namespace scene
