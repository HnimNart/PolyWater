#include <gtest/gtest.h>

#include "renderer/interfaces/render_graph_interface.hpp"
#include "renderer/interfaces/renderer_interface.hpp"

namespace
{
class RecordingContext : public IRenderContext
{
public:
  mutable std::vector<std::vector<BarrierInfo>> barriers;
  void submitBarriers(const std::vector<BarrierInfo>& value) const override
  {
    barriers.push_back(value);
  }
  void activatePass(uint32_t) override {}
};

class TestPass : public IRenderPass
{
public:
  TestPass(bool producer, int& executions) :
      m_producer(producer), m_executions(executions)
  {
  }
  void init() override {}
  void deinit() override {}
  std::string_view name() const override { return "Test"; }
  void setup(PassBuilder& builder) override
  {
    if (m_producer)
    {
      builder.write(RenderOutput::Linear, PipelineStage::RayTracing,
                    ResourceState::General);
      builder.write(RenderOutput::Albedo, PipelineStage::RayTracing,
                    ResourceState::General);
    }
    else
    {
      builder.read(RenderOutput::Linear, PipelineStage::Compute,
                   ResourceState::ShaderResource);
      builder.read(RenderOutput::Albedo, PipelineStage::Transfer,
                   ResourceState::TransferSrc);
    }
  }
  void execute(IRenderContext&) override { ++m_executions; }

private:
  bool m_producer;
  int& m_executions;
};

class LinearReader : public IRenderPass
{
public:
  void init() override {}
  void deinit() override {}
  std::string_view name() const override { return "Reader"; }
  void setup(PassBuilder& builder) override
  {
    builder.read(RenderOutput::Linear, PipelineStage::Fragment,
                 ResourceState::General);
  }
  void execute(IRenderContext&) override {}
};

RenderGraph makeGraph()
{
#ifdef PROFILE_APP
  return RenderGraph("test", nullptr);
#else
  return RenderGraph("test");
#endif
}

class FrameLimitRenderer : public IRenderer
{
public:
  void init(const std::string&) override {}
  void deinit() override {}
  void onResize(const WindowSize&) override {}
  void reload() override {}
  bool update(const scene::SceneResourcesManager&) override { return false; }
  void setRenderMode(const std::string&) override {}
  void render(IRenderContext&) override
  {
    if (!frameLimitReached())
      ++m_frameIndex;
  }
  std::shared_ptr<IDeviceAssets> deviceResources() noexcept override
  {
    return {};
  }
  IToneMapper& postProcessor() noexcept override { std::terminate(); }
  int64_t getImageDescriptor(RenderOutput) const override { return 0; }
  void saveImage(const std::filesystem::path&, int) const override {}
  void setDenoise(bool) override {}
};
}  // namespace

TEST(RenderGraph, PreservesFirstPassOutputsWhenPausedAndResumed)
{
  int producerExecutions = 0;
  int consumerExecutions = 0;
#ifdef PROFILE_APP
  RenderGraph graph("test", nullptr);
#else
  RenderGraph graph("test");
#endif
  graph.addPass(std::make_unique<TestPass>(true, producerExecutions));
  graph.addPass(std::make_unique<TestPass>(false, consumerExecutions));
  graph.compile();
  RecordingContext context;
  graph.execute(context);
  EXPECT_EQ(producerExecutions, 1);
  EXPECT_EQ(consumerExecutions, 1);

  context.barriers.clear();
  graph.execute(context, true, true);
  EXPECT_EQ(producerExecutions, 1);
  EXPECT_EQ(consumerExecutions, 2);
  ASSERT_GE(context.barriers.size(), 2u);
  ASSERT_EQ(context.barriers[0].size(), 2u);
  EXPECT_EQ(context.barriers[0][0].oldState, ResourceState::ShaderResource);
  EXPECT_EQ(context.barriers[0][0].srcStage, PipelineStage::Compute);
  EXPECT_EQ(context.barriers[0][1].oldState, ResourceState::TransferSrc);
  EXPECT_EQ(context.barriers[0][1].srcStage, PipelineStage::Transfer);

  context.barriers.clear();
  graph.execute(context, false, true);
  EXPECT_EQ(producerExecutions, 2);
  EXPECT_EQ(consumerExecutions, 3);
  ASSERT_FALSE(context.barriers.empty());
  EXPECT_EQ(context.barriers[0][0].oldState, ResourceState::ShaderResource);
}

TEST(RenderGraph, readWaitsForWriteInTheSameState)
{
  int executions = 0;
  RenderGraph graph = makeGraph();
  graph.addPass(std::make_unique<TestPass>(true, executions));
  graph.addPass(std::make_unique<LinearReader>());
  graph.compile();
  RecordingContext context;
  graph.execute(context);

  ASSERT_EQ(context.barriers.size(), 2u);
  ASSERT_EQ(context.barriers[1].size(), 1u);
  const BarrierInfo& barrier = context.barriers[1][0];
  EXPECT_EQ(barrier.oldState, ResourceState::General);
  EXPECT_EQ(barrier.newState, ResourceState::General);
  EXPECT_EQ(barrier.srcStage, PipelineStage::RayTracing);
  EXPECT_EQ(barrier.dstStage, PipelineStage::Fragment);
}
