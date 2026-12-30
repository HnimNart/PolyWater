#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "backend/interfaces/render_context_interface.hpp"
#include "backend/interfaces/rhi_definitions.hpp"
#include "render_pass_interface.hpp"


class RenderGraph
{
public:
#ifdef PROFILE_APP
  RenderGraph(std::string name, nvvk::ProfilerGpuTimer* gpuTimer) :
      m_name(std::move(name)), m_gpuTimer(gpuTimer){};
#else
  RenderGraph(std::string name) : m_name(std::move(name)){};
#endif
  const std::string& name() const noexcept { return m_name; }

  void addPass(std::unique_ptr<IRenderPass> pass);

  void init();

  void deinit();

  /**
   * @brief Finds the first pass of type T in the graph.
   * @return Pointer to the pass of type T, or nullptr if not found.
   */
  template <typename T> T* findPass()
  {
    for (const auto& pass : m_passes)
    {
      // Try to cast the base pointer (IRenderPass*) to the derived type (T*)
      T* castedPass = dynamic_cast<T*>(pass.get());
      if (castedPass)
      {
        return castedPass;
      }
    }
    return nullptr;
  }

  // Leaves out the passes that the features disable. This only works out the
  // barriers, so it is cheap to call again when the features change.
  void compile(const GraphFeatures& features = {});

  uint32_t numCmdBuffers() const
  {
    return static_cast<uint32_t>(m_passes.size());
  }

  // -----------------------------------------------------------------------
  // EXECUTE: Delegates to the Context
  // -----------------------------------------------------------------------
  // The first pass is the first enabled one. When preserving its outputs, the
  // graph must already have executed once.
  void execute(IRenderContext& ctx, bool skipFirstPass = false,
               bool preserveFirstPassOutputs = false);

private:
  struct CompiledPass
  {
    IRenderPass* pass;
    // Passed to ctx.activatePass(). Every pass has its own command buffer, also
    // when it is disabled, so this is the position in m_passes.
    uint32_t cmdIndex;
    std::vector<BarrierInfo> barriers;  // Submitted before the pass
  };
  using StateMap =
      std::unordered_map<RenderOutput, std::pair<ResourceState, PipelineStage>>;

  std::vector<std::unique_ptr<IRenderPass>> m_passes;
  std::vector<CompiledPass> m_compiledPasses;  // Only the enabled passes

  StateMap m_finalStates;
  std::vector<BarrierInfo> m_finalBarriers;
  StateMap m_endStates;
  // The end states of the last execution, which may have been compiled for
  // other features
  StateMap m_executedStates;

  std::string m_name = "";
#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
