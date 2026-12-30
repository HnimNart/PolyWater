#pragma once

#include <cstdint>

/**
 * @brief Decides which frames of a progressive render are worth denoising.
 *
 * Denoising stalls the CPU, and one more sample barely changes an image that
 * already has many. So the image is denoised when accumulation (re)starts,
 * then once every `interval` samples, and once more when accumulation ends.
 */
class DenoiseSchedule
{
public:
  struct Frame
  {
    uint32_t samples = 1;   // Frames in the image, including this one
    bool restarted = true;  // This frame is the first of a new image
    bool finished = false;  // No more frames will be added to the image
    uint32_t interval = 1;  // Samples between two denoised images
  };

  /**********************************************************/
  [[nodiscard]] bool isDue(const Frame& frame) const noexcept
  /**********************************************************/
  {
    if (m_samples == 0 || frame.restarted)
    {
      return true;
    }
    if (frame.finished)
    {
      return frame.samples != m_samples;
    }
    return frame.samples - m_samples >= frame.interval;
  }

  void markDenoised(const Frame& frame) noexcept { m_samples = frame.samples; }
  void invalidate() noexcept { m_samples = 0; }

private:
  uint32_t m_samples = 0;  // Samples in the last denoised image, 0 if none
};
