#pragma once

#include <string_view>

#include "backend/interfaces/pass_builder.hpp"
#include "backend/interfaces/render_context_interface.hpp"

#ifdef PROFILE_APP
namespace nvvk
{
class ProfilerGpuTimer;
}
#endif

class IRenderPass
{
public:
  virtual ~IRenderPass() = default;
#ifdef PROFILE_APP
  virtual void setGpuTimer(nvvk::ProfilerGpuTimer*) {}
#endif
  virtual void init() = 0;
  // A disabled pass keeps its shaders and state, but is left out of the graph
  virtual bool isEnabled(const GraphFeatures&) const { return true; }
  virtual void setup(PassBuilder& builder) = 0;
  virtual void execute(IRenderContext& ctx) = 0;
  virtual void deinit() = 0;
  virtual std::string_view name() const = 0;
};
