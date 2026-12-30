#pragma once
#include <unordered_map>
#include <vector>

#include "graph_features.hpp"
#include "rhi_definitions.hpp"

struct ResourceUsage
{
  RenderOutput resource;
  ResourceState state;
  PipelineStage stage;
  bool write;
  bool initialTransitionHandled;

  bool isWrite() const { return write; }
};

class PassBuilder
{
public:
  PassBuilder() = default;
  explicit PassBuilder(const GraphFeatures& features) : m_features(features) {}

  const GraphFeatures& features() const { return m_features; }

  // What resources do i need to read?
  void read(RenderOutput name, PipelineStage stage, ResourceState state)
  {
    m_usages.push_back({name, state, stage, false, false});
  }

  // I need to write to this Render Target
  void write(RenderOutput name, PipelineStage stage, ResourceState state,
             bool initialTransitionHandled = false)
  {
    m_usages.push_back({name, state, stage, true, initialTransitionHandled});
  }
  // Allow a pass to declare what state a resource must be in after the
  // pass
  void setFinalState(RenderOutput resource, ResourceState state,
                     PipelineStage stage = PipelineStage::BottomOfPipe)
  {
    m_finalStates[resource] = {state, stage};
  }
  const auto& getFinalStates() const { return m_finalStates; }

  const std::vector<ResourceUsage>& getUsages() const { return m_usages; }

private:
  GraphFeatures m_features;
  std::vector<ResourceUsage> m_usages;
  std::unordered_map<RenderOutput, std::pair<ResourceState, PipelineStage>>
      m_finalStates;
};
