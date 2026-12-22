#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>

namespace core
{

glm::mat4 composeTransform(const glm::vec3& translation,
                           const glm::vec4& rotationRaw,
                           const glm::vec3& scale);
/**
 * @brief Finds the world-space position of a local-space point. The inverse of
 * translationForPivot().
 */
glm::vec3 pivotToWorld(const glm::vec3& translation,
                       const glm::vec4& rotationRaw, const glm::vec3& scale,
                       const glm::vec3& localPivot);
/**
 * @brief Finds the translation that places a local-space point at a given
 * world-space position, for a transform with the given rotation and scale.
 */
glm::vec3 translationForPivot(const glm::vec3& worldPivot,
                              const glm::vec4& rotationRaw,
                              const glm::vec3& scale,
                              const glm::vec3& localPivot);
glm::mat3x4 computeNormalMatrix(const glm::mat4& transform);
glm::quat toQuat(const glm::vec4& rotationRaw);
glm::vec4 fromQuat(const glm::quat& rotationRaw);
glm::vec4 eulerToQuat(const glm::vec3& euler);

struct Ray
{
  glm::vec3 origin;
  glm::vec3 direction;
  float minDist = 1e-5f;
  float maxDist = 1e10f;
};

bool rayAABBIntersection(const Ray& ray, const glm::vec3& boxMin,
                         const glm::vec3& boxMax, float& t);

}  // namespace core
