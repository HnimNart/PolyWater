#pragma once

#include <bvh/v2/bvh.h>
#include <bvh/v2/node.h>
#include <bvh/v2/vec.h>

#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

namespace shaderio
{
struct MeshPrimitive;
}

namespace scene
{

struct Scene;
class SceneResourcesManager;

struct RayHit
{
  uint32_t instanceID;
  uint32_t primitiveIndex;  // Triangle index in the mesh
  float t;                  // Distance to hit
  float u, v;
};

class InstanceAccelerator
{
public:
  using Scalar = float;
  using Vec3 = bvh::v2::Vec<Scalar, 3>;
  using Node = bvh::v2::Node<Scalar, 3>;
  using Bvh = bvh::v2::Bvh<Node>;

  InstanceAccelerator() = default;

  /**
   * @brief Builds the TLAS (Instances) and BLAS (Meshes) for the scene. Nothing
   * is hit in a scene without instances.
   */
  void build(const Scene& scene);

  /**
   * @brief Rebuilds only the TLAS, after instances were moved or added. The
   * meshes must be the ones passed to the last build().
   */
  void updateInstances();

  /**
   * @brief Rebuilds what changed since the last call: everything if the meshes
   * changed, otherwise only the TLAS. Always pass the same resources.
   */
  void sync(const SceneResourcesManager& resources);

  /**
   * @brief Raycasts against the scene structure.
   */
  std::optional<RayHit> intersect(const glm::vec3& origin, const glm::vec3& dir,
                                  float tmin = 1e-4f, float tmax = 1e20F) const;

private:
  Bvh m_tlas;                   // TLAS
  std::vector<Bvh> m_meshBvhs;  // BLAS(one per mesh)
  const Scene* m_scene = nullptr;

  // Revisions of the resources at the last sync()
  std::optional<uint64_t> m_meshRevision;
  std::optional<uint64_t> m_contentRevision;
};

}  // namespace scene
