#include "scene_edits.hpp"

#include <algorithm>
#include <tuple>
#include <utility>
#include <vector>

#include "core/math.hpp"

namespace
{

// What the user can edit of an instance. The matrices follow from it, and the
// lightmap belongs to the bake.
struct InstanceEdit
{
  glm::vec3 translation;
  glm::vec4 rotation;
  glm::vec3 scale;
  uint32_t materialIndex;
  uint32_t meshIndex;
  MaterialType hitGroup;

  bool operator==(const InstanceEdit&) const = default;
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
                                           SceneResourcesManager& resources)
/**********************************************************/
{
  const auto read = [&resources](size_t index)
  {
    const shaderio::Instance& instance = resources.getInstances()[index];
    return InstanceEdit{.translation = instance.translation,
                        .rotation = instance.rotation,
                        .scale = instance.scale,
                        .materialIndex = instance.materialIndex,
                        .meshIndex = instance.meshIndex,
                        .hitGroup = instance.hit_group};
  };
  const auto write = [&resources](size_t index, const InstanceEdit& edit)
  {
    shaderio::Instance& instance = resources.getInstances()[index];
    instance.translation = edit.translation;
    instance.rotation = edit.rotation;
    instance.scale = edit.scale;
    instance.materialIndex = edit.materialIndex;
    instance.meshIndex = edit.meshIndex;
    instance.hit_group = edit.hitGroup;
    instance.transform = core::composeTransform(
        instance.translation, instance.rotation, instance.scale);
    instance.normalMatrix = core::computeNormalMatrix(instance.transform);
  };
  return history.trackList<InstanceEdit>(
      {.size = [&resources] { return resources.getInstances().size(); },
       .read = read,
       .write = write,
       .onApplied = [&resources] { resources.onInstanceChange(); },
       .revision = [&resources] { return resources.contentRevision(); }});
}

/**********************************************************/
core::EditHistory::SourceId
trackPunctualLights(core::EditHistory& history,
                    SceneResourcesManager& resources,
                    std::function<void()> onCountChanged)
/**********************************************************/
{
  const auto read = [&resources]
  {
    const auto& punctual = resources.sceneInfo().light.punctual;
    const int count = std::clamp(punctual.numLights, 0, MAX_LIGHTS);
    return LightsEdit{{punctual.lights, punctual.lights + count}};
  };
  const auto apply = [&resources, onCountChanged = std::move(onCountChanged)](
                         const LightsEdit& edit)
  {
    auto& punctual = resources.sceneInfo().light.punctual;
    const int count = static_cast<int>(edit.lights.size());
    const bool countChanged = punctual.numLights != count;
    std::ranges::copy(edit.lights, punctual.lights);
    punctual.numLights = count;
    resources.onLightChange(LightChangedBitMask::PunctualLightChanged);
    if (countChanged && onCountChanged)
    {
      onCountChanged();
    }
  };
  return history.track<LightsEdit>(read, apply);
}

}  // namespace scene
