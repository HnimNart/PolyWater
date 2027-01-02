#pragma once

#include <string>
#include <unordered_map>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "scene_definition.hpp"

namespace scene
{

class SceneLoader
{
public:
  SceneLoader() = default;
  ~SceneLoader() = default;

  /**
   * @brief Parses a JSON scene file and populates the intermediate
   * SceneDefinition struct.
   * @param filepath Path to the .json file.
   * @param outScene Reference to the SceneDefinition struct to fill.
   * @return true if successful, false otherwise.
   */
  [[nodiscard]] static bool load(const std::string& filepath,
                                 SceneDefinition& outScene);

private:
  // Convenience typedef for name-to-index lookups
  using IDMap = std::unordered_map<std::string, int>;
  using json = nlohmann::json;

  // --- Parsing Helpers ---
  static void parseAssets(const json& j, SceneDefinition& scene);
  static void parseMaterials(const json& j, SceneDefinition& scene);
  static void parseInstances(const json& j, SceneDefinition& scene);
  static void parseSceneInfo(const json& j, SceneDefinition& scene);

  // --- Utility / Math Converters ---
  static glm::vec3 parseVec3(const json& j,
                             const glm::vec3& defaultValue = glm::vec3(0.0f));
  static glm::vec4 parseVec4(const json& j,
                             const glm::vec4& defaultValue = glm::vec4(1.0f));
  static glm::vec2 parseVec2(const json& j,
                             const glm::vec2& defaultValue = glm::vec2(0.0f));

  // --- Enum Converters ---
  static MaterialType parseHitGroup(const std::string& type);
  static shaderio::LightType parseLightType(const std::string& type);
};

}  // namespace scene
