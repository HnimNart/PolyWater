#include "camera_jitter.hpp"

#include <algorithm>
#include <array>

#include <glm/gtc/matrix_transform.hpp>

#include "core/frustum.hpp"
#include "shaders/shared/structs.h"

namespace
{
// The shifts in pixels, from the Halton sequence of bases 2 and 3
constexpr std::array<glm::vec2, 8> kPixelOffsets{{{0.0f, -1.0f / 6.0f},
                                                  {-0.25f, 1.0f / 6.0f},
                                                  {0.25f, -7.0f / 18.0f},
                                                  {-0.375f, -1.0f / 18.0f},
                                                  {0.125f, 5.0f / 18.0f},
                                                  {-0.125f, -5.0f / 18.0f},
                                                  {0.375f, 1.0f / 18.0f},
                                                  {-0.4375f, 7.0f / 18.0f}}};
}  // namespace

/**********************************************************/
glm::vec2 computeCameraJitter(bool enabled, uint64_t frameNumber,
                              glm::vec2 imageSize)
/**********************************************************/
{
  if (!enabled)
    return glm::vec2(0.0f);
  return kPixelOffsets[frameNumber % kPixelOffsets.size()] * 2.0f / imageSize;
}

/**********************************************************/
shaderio::SceneInfo withJitter(shaderio::SceneInfo sceneInfo, glm::vec2 jitter)
/**********************************************************/
{
  sceneInfo.projMatrix =
      glm::translate(glm::mat4(1.0f), glm::vec3(jitter, 0.0f)) *
      sceneInfo.projMatrix;
  sceneInfo.projInvMatrix = glm::inverse(sceneInfo.projMatrix);
  sceneInfo.viewProjMatrix = sceneInfo.projMatrix * sceneInfo.viewMatrix;
  const core::Frustum frustum =
      core::extractFrustumPlanes(sceneInfo.viewProjMatrix);
  std::copy(std::begin(frustum.planes), std::end(frustum.planes),
            sceneInfo.frustumPlanes);
  return sceneInfo;
}
