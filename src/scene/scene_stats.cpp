#include "scene_stats.hpp"

#include <vector>

#include <glm/glm.hpp>

#include "resources/scene_resources.hpp"

namespace
{

/**********************************************************/
void addMesh(scene::GeometryCount& count, const shaderio::MeshPrimitive& mesh)
/**********************************************************/
{
  count.triangles += mesh.triMesh.indices.count / 3;
  count.vertices += mesh.triMesh.positions.count;
  count.meshlets += mesh.meshlet.meshlets.count;
}

/**********************************************************/
void growBounds(shaderio::BoundingBox& bounds, const shaderio::BoundingBox& box,
                const glm::mat4& transform)
/**********************************************************/
{
  if (box.min.x > box.max.x)
  {
    return;  // Empty
  }
  for (int corner = 0; corner < 8; ++corner)
  {
    const glm::vec3 local((corner & 1) ? box.max.x : box.min.x,
                          (corner & 2) ? box.max.y : box.min.y,
                          (corner & 4) ? box.max.z : box.min.z);
    const glm::vec3 world(transform * glm::vec4(local, 1.0f));
    bounds.min = glm::min(bounds.min, world);
    bounds.max = glm::max(bounds.max, world);
  }
}

}  // namespace

namespace scene
{

/**********************************************************/
SceneStats computeSceneStats(const SceneResourcesManager& resources)
/**********************************************************/
{
  const Scene& scene = resources.data();
  SceneStats stats;
  stats.instances = scene.instances.size();
  stats.meshes = scene.meshes.size();
  stats.materials = scene.materials.size();
  stats.textures = resources.textureImageMap().size();

  // Geometry
  for (const auto& mesh : scene.meshes)
  {
    addMesh(stats.loaded, mesh);
  }
  std::vector<bool> used(scene.meshes.size(), false);
  stats.unusedMeshes = scene.meshes.size();
  for (const auto& instance : scene.instances)
  {
    if (instance.meshIndex >= scene.meshes.size())
    {
      continue;
    }
    const auto& mesh = scene.meshes[instance.meshIndex];
    addMesh(stats.placed, mesh);
    growBounds(stats.bounds, mesh.bbox, instance.transform);
    if (!used[instance.meshIndex])
    {
      used[instance.meshIndex] = true;
      --stats.unusedMeshes;
    }
  }

  // Lights
  for (const auto& light : scene.punctualLights)
  {
    switch (light.type)
    {
      case shaderio::LightType::ePoint:
        ++stats.pointLights;
        break;
      case shaderio::LightType::eSpot:
        ++stats.spotLights;
        break;
      case shaderio::LightType::eDirectional:
        ++stats.directionalLights;
        break;
      default:
        break;
    }
  }
  stats.emissiveTriangles = scene.sceneInfo.light.areaLight.nTriangles;

  // Memory
  for (const auto& data : scene.meshData)
  {
    stats.meshBytes += data.size();
  }
  for (const auto& [name, image] : resources.textureImageMap())
  {
    stats.textureBytes += image.pixels.size();
  }
  if (scene.sceneInfo.light.useEnv)
  {
    stats.envmapBytes = resources.getEnvmap().pixels.size();
  }
  return stats;
}

}  // namespace scene
