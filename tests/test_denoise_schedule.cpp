#include <gtest/gtest.h>

#include <vector>

#include "renderer/denoise_schedule.hpp"

namespace
{
// Mirrors how VulkanRenderer counts frames, and records the denoised ones
class Render
{
public:
  uint32_t maxFrames = 0;
  uint32_t interval = 4;
  std::vector<uint32_t> denoised;  // Sample count of each denoised image

  void reset() { m_frameIndex = 0; }

  /**********************************************************/
  void run(int frames)
  /**********************************************************/
  {
    for (int i = 0; i < frames; ++i)
    {
      const bool limited = maxFrames > 0 && m_frameIndex >= maxFrames;
      const uint32_t samples = limited ? m_frameIndex : m_frameIndex + 1;
      const DenoiseSchedule::Frame frame{.samples = samples,
                                         .restarted = m_frameIndex == 0,
                                         .finished = maxFrames > 0 &&
                                                     samples >= maxFrames,
                                         .interval = interval};
      if (m_schedule.isDue(frame))
      {
        denoised.push_back(samples);
        m_schedule.markDenoised(frame);
      }
      if (!limited)
        ++m_frameIndex;
    }
  }

private:
  uint32_t m_frameIndex = 0;
  DenoiseSchedule m_schedule;
};

using Samples = std::vector<uint32_t>;
}  // namespace

TEST(DenoiseSchedule, runsOncePerInterval)
{
  Render render;
  render.run(12);
  EXPECT_EQ(render.denoised, (Samples{1, 5, 9}));
}

TEST(DenoiseSchedule, intervalOfOneRunsEveryFrame)
{
  Render render;
  render.interval = 1;
  render.run(3);
  EXPECT_EQ(render.denoised, (Samples{1, 2, 3}));
}

TEST(DenoiseSchedule, stopsAfterDenoisingTheFinalImage)
{
  Render render;
  render.maxFrames = 7;
  render.run(50);
  EXPECT_EQ(render.denoised, (Samples{1, 5, 7}));
}

TEST(DenoiseSchedule, restartIsDenoisedAtOnce)
{
  Render render;
  render.run(3);
  render.reset();
  render.run(1);
  render.reset();
  render.run(1);
  EXPECT_EQ(render.denoised, (Samples{1, 1, 1}));
}

TEST(DenoiseSchedule, restartIsDenoisedWithALimitOfOneFrame)
{
  Render render;
  render.maxFrames = 1;
  render.run(5);
  render.reset();
  render.run(5);
  EXPECT_EQ(render.denoised, (Samples{1, 1}));
}

TEST(DenoiseSchedule, followsChangesToTheLimit)
{
  Render render;
  render.run(7);
  render.maxFrames = 3;  // Already passed, so the image is final as it is
  render.run(5);
  EXPECT_EQ(render.denoised, (Samples{1, 5, 7}));
  render.maxFrames = 9;
  render.run(5);
  EXPECT_EQ(render.denoised, (Samples{1, 5, 7, 9}));
}
