#pragma once

#include "render_pass_interface.hpp"
#include "renderer/denoise_schedule.hpp"

// A pass that denoises the Linear image into Denoised, in the frames that
// DenoiseSchedule picks. In the other frames it shows the last result.
class IDenoisePass : public IRenderPass
{
public:
  // True after an error while running. The pass then only passes the noisy
  // image on, and should be removed from the graph.
  bool failed() const { return m_failed; }

protected:
  DenoiseSchedule m_schedule;
  bool m_failed = false;
};
