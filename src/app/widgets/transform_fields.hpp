#pragma once

#include <limits>

#include <glm/glm.hpp>

#include "shaders/shared/structs.h"

namespace app
{

/**
 * @brief Keeps the numbers shown for a value that is stored in another form, so
 * that they do not jump when the conversion is ambiguous. They are only
 * refreshed when the stored value was changed elsewhere.
 */
struct CachedField
{
  glm::vec4 stored{std::numeric_limits<float>::quiet_NaN()};
  glm::vec3 shown{0.0f};
};

// Keeps a scale component away from zero, but preserves its sign.
[[nodiscard]] float clampScale(float scale) noexcept;

// Local-space point that rotation and scale leave in place. It is the center of
// the bounds, because meshes are often authored far from their origin.
[[nodiscard]] glm::vec3 transformPivot(const shaderio::BoundingBox& bbox);

// Recomputes the matrices from the position, rotation and scale.
void updateMatrices(shaderio::Instance& instance);

/**
 * @brief Position, rotation and scale rows. Call inside a property table.
 * Rotation and scale work around the pivot, so they also change the position.
 * @return true if the instance changed. Its matrices are updated.
 */
bool transformFields(shaderio::Instance& instance,
                     const shaderio::BoundingBox& bbox, CachedField& rotation);

}  // namespace app
