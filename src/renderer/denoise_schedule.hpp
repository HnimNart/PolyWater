#pragma once

#include <cstdint>

#include "backend/interfaces/denoise_settings.hpp"

/**
 * @brief Decides which frames of a progressive render are worth denoising.
 *
 * Denoising takes GPU time, and one more sample barely changes an image that
 * already has many. So the image is denoised when accumulation (re)starts,
 * then once every `interval` samples, and once more when accumulation ends.
 */
class DenoiseSchedule
{
public:
  /**********************************************************/
  [[nodiscard]] bool isDue(const DenoiseFrame& frame) const noexcept
  /**********************************************************/
  {
    if (m_samples == 0 || frame.frameIndex == 0)
    {
      return true;
    }
    const uint32_t samples = samplesIn(frame);
    if (frame.maxFrames > 0 && samples >= frame.maxFrames)
    {
      return samples != m_samples;  // The image is final
    }
    return samples - m_samples >= frame.interval;
  }

  /**********************************************************/
  void markDenoised(const DenoiseFrame& frame) noexcept
  /**********************************************************/
  {
    m_samples = samplesIn(frame);
  }

  void invalidate() noexcept { m_samples = 0; }

private:
  // Samples in the image after this frame, which adds none past the limit
  /**********************************************************/
  static uint32_t samplesIn(const DenoiseFrame& frame) noexcept
  /**********************************************************/
  {
    const bool limited =
        frame.maxFrames > 0 && frame.frameIndex >= frame.maxFrames;
    return limited ? frame.frameIndex : frame.frameIndex + 1;
  }

  uint32_t m_samples = 0;  // Samples in the last denoised image, 0 if none
};
