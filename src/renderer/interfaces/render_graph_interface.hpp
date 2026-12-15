#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "backend/interfaces/render_context_interface.hpp"
#include "backend/interfaces/rhi_definitions.hpp"
#include "render_pass_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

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

  void compile();

  uint32_t numCmdBuffers() const
  {
    return static_cast<uint32_t>(m_passes.size());
  }

  // -----------------------------------------------------------------------
  // EXECUTE: Delegates to the Context
  // -----------------------------------------------------------------------
  // When preserving outputs, the graph must already have executed once.
  void execute(IRenderContext& ctx, bool skipFirstPass = false,
               bool preserveFirstPassOutputs = false) const;

private:
  std::vector<std::unique_ptr<IRenderPass>> m_passes;
  std::vector<std::vector<BarrierInfo>>
      m_barriers;  // List of barriers per pass

  // Per-pass command buffer index assigned during compile().
  // Entry i is the index passed to ctx.activatePass() before pass i executes.
  // In the current "one command buffer per pass" model this is always i.
  std::vector<uint32_t> m_passCmdIndex;

  std::unordered_map<RenderOutput, std::pair<ResourceState, PipelineStage>>
      m_finalStates;
  std::vector<BarrierInfo> m_finalBarriers;
  std::unordered_map<RenderOutput, std::pair<ResourceState, PipelineStage>>
      m_endStates;

  std::string m_name = "";
#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
