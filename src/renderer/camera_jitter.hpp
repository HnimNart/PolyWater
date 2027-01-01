#pragma once

#include <cstdint>

#include <glm/glm.hpp>

// Forward declarations
namespace shaderio
{
struct SceneInfo;
}

/**
 * @brief Shift of the image in a frame, by less than half a pixel.
 * @param enabled False gives a shift of zero
 * @param imageSize In pixels
 * @return The shift in normalized device coordinates
 */
[[nodiscard]] glm::vec2 computeCameraJitter(bool enabled, uint64_t frameNumber,
                                            glm::vec2 imageSize);

// The same camera, with its image shifted by the jitter
[[nodiscard]] shaderio::SceneInfo withJitter(shaderio::SceneInfo sceneInfo,
                                             glm::vec2 jitter);
