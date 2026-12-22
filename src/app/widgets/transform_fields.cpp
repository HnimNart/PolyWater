#include "transform_fields.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/type_ptr.hpp>

#include "core/math.hpp"
#include "property_editor.hpp"

namespace
{

constexpr float kMinScale = 1e-4f;

}  // namespace

namespace app
{

/**********************************************************/
float clampScale(float scale) noexcept
/**********************************************************/
{
  return std::copysign(std::max(std::abs(scale), kMinScale), scale);
}

/**********************************************************/
glm::vec3 transformPivot(const shaderio::BoundingBox& bbox)
/**********************************************************/
{
  return (bbox.min + bbox.max) * 0.5f;
}

/**********************************************************/
void updateMatrices(shaderio::Instance& instance)
/**********************************************************/
{
  instance.transform = core::composeTransform(
      instance.translation, instance.rotation, instance.scale);
  instance.normalMatrix = core::computeNormalMatrix(instance.transform);
}

/**********************************************************/
bool transformFields(shaderio::Instance& instance,
                     const shaderio::BoundingBox& bbox, CachedField& rotation)
/**********************************************************/
{
  namespace PE = app;
  if (rotation.stored != instance.rotation)
  {
    rotation.stored = instance.rotation;
    rotation.shown =
        glm::degrees(glm::eulerAngles(core::toQuat(instance.rotation)));
  }

  bool changed =
      PE::DragFloat3("Position", glm::value_ptr(instance.translation), 0.1f);

  const glm::vec3 pivot = transformPivot(bbox);
  const glm::vec3 worldPivot = core::pivotToWorld(
      instance.translation, instance.rotation, instance.scale, pivot);
  bool pivoted = false;
  if (PE::DragFloat3("Rotation", glm::value_ptr(rotation.shown), 0.5f))
  {
    instance.rotation = core::eulerToQuat(rotation.shown);
    rotation.stored = instance.rotation;
    pivoted = true;
  }
  if (PE::DragFloat3("Scale", glm::value_ptr(instance.scale), 0.05f))
  {
    for (int i = 0; i < 3; ++i)
    {
      instance.scale[i] = clampScale(instance.scale[i]);
    }
    pivoted = true;
  }

  if (pivoted)
  {
    instance.translation = core::translationForPivot(
        worldPivot, instance.rotation, instance.scale, pivot);
    changed = true;
  }
  if (changed)
  {
    updateMatrices(instance);
  }
  return changed;
}

}  // namespace app
