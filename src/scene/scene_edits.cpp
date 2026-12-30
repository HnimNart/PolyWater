#include "scene_edits.hpp"

#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/math.hpp"

namespace
{

// What the user can edit of an instance. The matrices follow from it, and the
// lightmap belongs to the bake.
struct InstanceEdit
{
  scene::InstanceEntry entry;  // Complete, to put a removed instance back

  /**********************************************************/
  bool operator==(const InstanceEdit& other) const
  /**********************************************************/
  {
    const auto fields = [](const scene::InstanceEntry& entry)
    {
      const shaderio::Instance& instance = entry.instance;
      return std::tie(instance.translation, instance.rotation, instance.scale,
                      instance.materialIndex, instance.meshIndex,
                      instance.hit_group, entry.name);
    };
    return fields(entry) == fields(other.entry);
  }
};

struct MaterialEdit
{
  shaderio::Material material;

  /**********************************************************/
  bool operator==(const MaterialEdit& other) const
  /**********************************************************/
  {
    const auto fields = [](const shaderio::Material& material)
    {
      return std::tie(material.baseColorFactor, material.ior,
                      material.asymmetry, material.emission,
                      material.metallicFactor, material.roughnessFactor,
                      material.sigma_t, material.baseColorTextureIndex,
                      material.checkerColor, material.checkerScale);
    };
    return fields(material) == fields(other.material);
  }
};

// All lights are one value, because adding or removing one moves the others
struct LightsEdit
{
  std::vector<shaderio::PunctualLight> lights;

  /**********************************************************/
  bool operator==(const LightsEdit& other) const
  /**********************************************************/
  {
    const auto fields = [](const shaderio::PunctualLight& light)
    {
      return std::tie(light.position, light.intensity, light.direction,
                      light.type, light.color, light.coneAngle);
    };
    return std::ranges::equal(lights, other.lights, {}, fields, fields);
  }
};

}  // namespace

namespace scene
{

/**********************************************************/
core::EditHistory::SourceId trackInstances(core::EditHistory& history,
                                           SceneResourcesManager& resources,
                                           std::function<void()> onCountChanged)
/**********************************************************/
{
  const auto read = [&resources](size_t index)
  {
    return InstanceEdit{
        resources.instanceEntry(static_cast<InstanceID>(index))};
  };
  const auto write = [&resources](size_t index, const InstanceEdit& edit)
  {
    const shaderio::Instance& stored = edit.entry.instance;
    shaderio::Instance& instance = resources.getInstances()[index];
    instance.translation = stored.translation;
    instance.rotation = stored.rotation;
    instance.scale = stored.scale;
    instance.materialIndex = stored.materialIndex;
    instance.meshIndex = stored.meshIndex;
    instance.hit_group = stored.hit_group;
    instance.transform = core::composeTransform(
        instance.translation, instance.rotation, instance.scale);
    instance.normalMatrix = core::computeNormalMatrix(instance.transform);
  };
  const auto splice =
      [&resources, onCountChanged = std::move(onCountChanged)](
          size_t first, size_t count, const std::vector<InstanceEdit>& edits)
  {
    std::vector<InstanceEntry> entries;
    entries.reserve(edits.size());
    for (const InstanceEdit& edit : edits)
    {
      entries.push_back(edit.entry);
    }
    resources.replaceInstances(first, count, entries);
    if (onCountChanged)
    {
      onCountChanged();
    }
  };
  return history.trackList<InstanceEdit>(
      {.size = [&resources] { return resources.getInstances().size(); },
       .read = read,
       .write = write,
       .onApplied = [&resources] { resources.onInstanceChange(); },
       .revision =
           [&resources]
       {
         // Both only grow, so the sum changes with each of them
         return resources.contentRevision() + resources.lightmapRevision();
       },
       .splice = splice});
}

/**********************************************************/
core::EditHistory::SourceId trackMaterials(core::EditHistory& history,
                                           SceneResourcesManager& resources)
/**********************************************************/
{
  return history.trackList<MaterialEdit>(
      {.size = [&resources] { return resources.getMaterials().size(); },
       .read = [&resources](size_t index)
       { return MaterialEdit{resources.getMaterials()[index]}; },
       .write = [&resources](size_t index, const MaterialEdit& edit)
       { resources.getMaterials()[index] = edit.material; },
       .onApplied = [&resources] { resources.onMaterialChange(); },
       .revision = [&resources] { return resources.contentRevision(); }});
}

/**********************************************************/
core::EditHistory::SourceId trackMeshes(core::EditHistory& history,
                                        SceneResourcesManager& resources)
/**********************************************************/
{
  using Names = std::unordered_map<std::string, MeshID>;
  return history.track<Names>([&resources] { return resources.meshMap(); },
                              [&resources](const Names& names)
                              { resources.setMeshNames(names); }, [&resources]
                              { return resources.contentRevision(); });
}

/**********************************************************/
core::EditHistory::SourceId trackTextures(core::EditHistory& history,
                                          SceneResourcesManager& resources)
/**********************************************************/
{
  using Names = std::unordered_map<std::string, TextureID>;
  return history.track<Names>(
      [&resources] { return resources.textureMap(); },
      [&resources](const Names& names) { resources.setTextureNames(names); },
      [&resources] { return resources.contentRevision(); });
}

/**********************************************************/
core::EditHistory::SourceId
trackPunctualLights(core::EditHistory& history,
                    SceneResourcesManager& resources,
                    std::function<void()> onCountChanged)
/**********************************************************/
{
  const auto read = [&resources]
  { return LightsEdit{resources.getPunctualLights()}; };
  const auto apply = [&resources, onCountChanged = std::move(onCountChanged)](
                         const LightsEdit& edit)
  {
    auto& lights = resources.getPunctualLights();
    const bool countChanged = lights.size() != edit.lights.size();
    lights = edit.lights;
    resources.onLightChange(LightChangedBitMask::PunctualLightChanged);
    if (countChanged && onCountChanged)
    {
      onCountChanged();
    }
  };
  return history.track<LightsEdit>(read, apply);
}

}  // namespace scene
