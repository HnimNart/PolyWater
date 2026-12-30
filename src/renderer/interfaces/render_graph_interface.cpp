#include "render_graph_interface.hpp"

#include <iostream>

/**********************************************************/
void RenderGraph::addPass(std::unique_ptr<IRenderPass> pass)
/**********************************************************/
{
#ifdef PROFILE_APP
  pass->setGpuTimer(m_gpuTimer);
#endif
  m_passes.push_back(std::move(pass));
}

/**********************************************************/
void RenderGraph::init()
/**********************************************************/
{
  for (auto& p : m_passes)
  {
    p->init();
  }
}

/**********************************************************/
void RenderGraph::deinit()
/**********************************************************/
{
  for (auto& p : m_passes)
  {
    p->deinit();
  }
  m_compiledPasses.clear();
  m_passes.clear();
}

/**********************************************************/
void RenderGraph::compile(const GraphFeatures& features)
/**********************************************************/
{
  m_compiledPasses.clear();
  m_finalBarriers.clear();
  m_finalStates.clear();
  m_endStates.clear();

  struct CurrentState
  {
    ResourceState state = ResourceState::Undefined;
    PipelineStage stage = PipelineStage::TopOfPipe;
    bool hasBeenProduced = false;  // Track if someone has written to this
    bool hasBeenUsed = false;
    bool lastWasWrite = false;
  };

  std::unordered_map<RenderOutput, CurrentState> globalState;

  for (size_t i = 0; i < m_passes.size(); ++i)
  {
    if (!m_passes[i]->isEnabled(features))
      continue;

    CompiledPass& compiled = m_compiledPasses.emplace_back(
        CompiledPass{m_passes[i].get(), static_cast<uint32_t>(i), {}});
    PassBuilder builder(features);
    m_passes[i]->setup(builder);

    for (const auto& usage : builder.getUsages())
    {
      CurrentState& current = globalState[usage.resource];

      // --- VALIDATION CHECK ---
      // If we are reading but nobody has written to this resource yet...
      if (!usage.isWrite() && !current.hasBeenProduced)
      {
        std::cerr << "[RenderGraph Warning] Pass " << i
                  << " is reading from Resource " << (int) usage.resource
                  << " but it has not been written to yet! (Missing Producer)"
                  << std::endl;
      }

      // Logic to determine if a barrier is needed
      bool stateChange = (current.state != usage.state);
      // A read has to wait for the last write, in every stage that reads
      bool hazard = usage.isWrite() || current.lastWasWrite ||
                    current.stage != usage.stage;
      bool skipInitialTransition = !current.hasBeenUsed && usage.isWrite() &&
                                   usage.initialTransitionHandled;

      if (!skipInitialTransition && (stateChange || hazard))
      {
        BarrierInfo barrier;
        barrier.resource = usage.resource;
        barrier.oldState = current.state;
        barrier.srcStage = current.stage;
        barrier.newState = usage.state;
        barrier.dstStage = usage.stage;

        compiled.barriers.push_back(barrier);
      }

      // Update the tracker
      current.state = usage.state;
      current.stage = usage.stage;
      current.hasBeenUsed = true;
      current.lastWasWrite = usage.isWrite();

      // Mark as produced if this usage is a write operation
      if (usage.isWrite())
      {
        current.hasBeenProduced = true;
      }
    }

    // Collect intended final states from this pass
    for (const auto& [resource, finalIntent] : builder.getFinalStates())
    {
      m_finalStates[resource] = finalIntent;
    }
  }

  // Now that we know the very last state of every resource, check if any
  // of them need to be transitioned to a specific final exported state.
  for (const auto& [resource, finalIntent] : m_finalStates)
  {
    auto it = globalState.find(resource);
    if (it != globalState.end())
    {
      const CurrentState& current = it->second;
      ResourceState finalState = finalIntent.first;
      PipelineStage finalStage = finalIntent.second;

      if (current.state != finalState)
      {
        BarrierInfo barrier;
        barrier.resource = resource;
        barrier.oldState = current.state;
        barrier.srcStage = current.stage;
        barrier.newState = finalState;
        barrier.dstStage = finalStage;

        m_finalBarriers.push_back(barrier);
      }
      it->second.state = finalIntent.first;
      it->second.stage = finalIntent.second;
    }
  }
  for (const auto& [resource, state] : globalState)
    m_endStates[resource] = {state.state, state.stage};
}

/**********************************************************/
void RenderGraph::execute(IRenderContext& ctx, bool skipFirstPass,
                          bool preserveFirstPassOutputs)
/**********************************************************/
{
  for (size_t i = 0; i < m_compiledPasses.size(); ++i)
  {
    const CompiledPass& compiled = m_compiledPasses[i];
    ctx.activatePass(compiled.cmdIndex);
    if (!compiled.barriers.empty())
    {
      if (preserveFirstPassOutputs && i == 0)
      {
        auto barriers = compiled.barriers;
        for (auto& barrier : barriers)
        {
          auto it = m_executedStates.find(barrier.resource);
          if (it != m_executedStates.end())
          {
            barrier.oldState = it->second.first;
            barrier.srcStage = it->second.second;
          }
        }
        ctx.submitBarriers(barriers);
      }
      else
        ctx.submitBarriers(compiled.barriers);
    }
    if (!skipFirstPass || i != 0)
    {
      ctx.beginDebugLabel(compiled.pass->name());
      compiled.pass->execute(ctx);
      ctx.endDebugLabel();
    }
  }

  // Submit Final Export Barriers into the last active command buffer.
  if (!m_finalBarriers.empty())
  {
    ctx.submitBarriers(m_finalBarriers);
  }

  // End the last active command buffer.
  ctx.activatePass(kEndPassIndex);
  m_executedStates = m_endStates;
}
