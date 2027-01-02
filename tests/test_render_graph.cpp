#include <gtest/gtest.h>

#include "renderer/camera_jitter.hpp"
#include "renderer/graph_features.hpp"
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
  std::vector<uint32_t> activated;
  void activatePass(uint32_t index) override { activated.push_back(index); }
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

// Writes the tone map input like the shadow denoiser, from an earlier Linear
class OptionalPass : public IRenderPass
{
public:
  void init() override {}
  void deinit() override {}
  std::string_view name() const override { return "Optional"; }
  bool isEnabled(const GraphFeatures& features) const override
  {
    return features.splitLighting;
  }
  void setup(PassBuilder& builder) override
  {
    builder.read(RenderOutput::Linear, PipelineStage::Compute,
                 ResourceState::General);
    builder.write(RenderOutput::Denoised, PipelineStage::Compute,
                  ResourceState::General);
  }
  void execute(IRenderContext&) override {}
};

class ToneMapInputReader : public IRenderPass
{
public:
  void init() override {}
  void deinit() override {}
  std::string_view name() const override { return "Reader"; }
  void setup(PassBuilder& builder) override
  {
    builder.read(builder.features().toneMapInput, PipelineStage::Fragment,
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
      ++m_accumulatedFrames;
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

TEST(RenderGraph, leavesOutDisabledPasses)
{
  int executions = 0;
  RenderGraph graph = makeGraph();
  graph.addPass(std::make_unique<TestPass>(true, executions));
  graph.addPass(std::make_unique<OptionalPass>());
  graph.addPass(std::make_unique<ToneMapInputReader>());

  graph.compile();
  RecordingContext context;
  graph.execute(context);
  // The command buffers of the other passes keep their index
  EXPECT_EQ(context.activated, (std::vector<uint32_t>{0, 2, kEndPassIndex}));

  graph.compile(
      {.splitLighting = true, .toneMapInput = RenderOutput::Denoised});
  EXPECT_EQ(graph.numCmdBuffers(), 3u);
  context.activated.clear();
  graph.execute(context);
  EXPECT_EQ(context.activated, (std::vector<uint32_t>{0, 1, 2, kEndPassIndex}));
}

TEST(RenderGraph, readWaitsForWriteInTheSameState)
{
  int executions = 0;
  RenderGraph graph = makeGraph();
  graph.addPass(std::make_unique<TestPass>(true, executions));
  graph.addPass(std::make_unique<ToneMapInputReader>());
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

TEST(RenderGraph, preservesOutputsAcrossCompiles)
{
  int executions = 0;
  RenderGraph graph = makeGraph();
  graph.addPass(std::make_unique<TestPass>(true, executions));
  graph.addPass(std::make_unique<OptionalPass>());
  graph.addPass(std::make_unique<ToneMapInputReader>());
  graph.compile();
  RecordingContext context;
  graph.execute(context);

  // Linear was last read by the fragment stage, whatever comes next
  graph.compile(
      {.splitLighting = true, .toneMapInput = RenderOutput::Denoised});
  context.barriers.clear();
  graph.execute(context, false, true);
  ASSERT_FALSE(context.barriers.empty());
  EXPECT_EQ(context.barriers[0][0].resource, RenderOutput::Linear);
  EXPECT_EQ(context.barriers[0][0].oldState, ResourceState::General);
  EXPECT_EQ(context.barriers[0][0].srcStage, PipelineStage::Fragment);
}

namespace
{
constexpr PipelineTraits kRaster{.splitsLighting = true, .writesDepth = true};
constexpr PipelineTraits kPathTracing{.accumulates = true,
                                      .denoisesImage = true};

/**********************************************************/
GraphFeatures featuresOf(const PipelineTraits& traits, bool shadowDenoise,
                         bool denoiseImage, RenderOutput shownOutput,
                         bool taa = false, bool texelGrid = false)
/**********************************************************/
{
  const RasterSettings raster{.lightmapTexelGrid = texelGrid, .taa = taa};
  const ShadowDenoiseSettings settings{.enabled = shadowDenoise};
  return makeGraphFeatures(traits,
                           {.raster = raster,
                            .shadowDenoise = settings,
                            .denoiseImage = denoiseImage},
                           shownOutput);
}
}  // namespace

TEST(GraphFeatures, splitsLightingOnlyWhenNeeded)
{
  GraphFeatures features =
      featuresOf(kRaster, false, false, RenderOutput::ToneMapped);
  EXPECT_FALSE(features.splitLighting);
  EXPECT_EQ(features.toneMapInput, RenderOutput::Linear);

  // Showing one of its images needs the split too
  features = featuresOf(kRaster, false, false, RenderOutput::SkyLight);
  EXPECT_TRUE(features.splitLighting);
  EXPECT_EQ(features.toneMapInput, RenderOutput::Denoised);
  EXPECT_EQ(features.shownOutput, RenderOutput::SkyLight);

  EXPECT_TRUE(
      featuresOf(kRaster, true, false, RenderOutput::ToneMapped).splitLighting);
  EXPECT_FALSE(featuresOf(kPathTracing, true, false, RenderOutput::ToneMapped)
                   .splitLighting);
}

TEST(GraphFeatures, combinesTraitsForHybridPipelines)
{
  constexpr PipelineTraits hybrid{
      .accumulates = true, .splitsLighting = true, .writesDepth = true};
  const GraphFeatures features =
      featuresOf(hybrid, true, false, RenderOutput::AccumLinear);
  EXPECT_TRUE(features.splitLighting);
  EXPECT_EQ(features.toneMapInput, RenderOutput::Denoised);
  EXPECT_EQ(features.shownOutput, RenderOutput::AccumLinear);
  EXPECT_TRUE(isOutputAvailable(hybrid, RenderOutput::ShadowRatio));

  // Without its own OIDN pass, that setting must not change the tone map input
  EXPECT_EQ(
      featuresOf(hybrid, false, true, RenderOutput::ToneMapped).toneMapInput,
      RenderOutput::Linear);
}

TEST(GraphFeatures, showsNormalsThroughTheToneMappedImage)
{
  for (const PipelineTraits& traits : {kRaster, kPathTracing})
  {
    const GraphFeatures features =
        featuresOf(traits, false, false, RenderOutput::Normal);
    EXPECT_TRUE(features.showNormals);
    EXPECT_EQ(features.shownOutput, RenderOutput::ToneMapped);
    EXPECT_EQ(features.toneMapInput, RenderOutput::Linear);
  }
  EXPECT_FALSE(
      featuresOf(kRaster, false, false, RenderOutput::ToneMapped).showNormals);
}

TEST(GraphFeatures, showsOnlyOutputsThatThePipelineProduces)
{
  const auto shown =
      [](const PipelineTraits& traits, bool denoise, RenderOutput output)
  { return featuresOf(traits, false, denoise, output).shownOutput; };

  EXPECT_EQ(shown(kPathTracing, false, RenderOutput::AccumLinear),
            RenderOutput::AccumLinear);
  EXPECT_EQ(shown(kRaster, false, RenderOutput::AccumLinear),
            RenderOutput::ToneMapped);
  EXPECT_EQ(shown(kPathTracing, false, RenderOutput::ShadowRatio),
            RenderOutput::ToneMapped);
  EXPECT_EQ(shown(kPathTracing, false, RenderOutput::DepthBuffer),
            RenderOutput::ToneMapped);
  EXPECT_EQ(shown(kRaster, false, RenderOutput::Swapchain),
            RenderOutput::ToneMapped);
  EXPECT_EQ(shown(kRaster, false, RenderOutput::Denoised),
            RenderOutput::Linear);
  EXPECT_EQ(shown(kPathTracing, true, RenderOutput::Denoised),
            RenderOutput::Denoised);
}

TEST(GraphFeatures, usesTaaOnlyForTheFinalImageOfRasterPipelines)
{
  const GraphFeatures features =
      featuresOf(kRaster, true, false, RenderOutput::ToneMapped, true);
  EXPECT_TRUE(features.taa);
  EXPECT_TRUE(features.splitLighting);
  EXPECT_EQ(features.litImage, RenderOutput::Denoised);
  EXPECT_EQ(features.toneMapInput, RenderOutput::Antialiased);

  EXPECT_FALSE(
      featuresOf(kPathTracing, false, false, RenderOutput::ToneMapped, true)
          .taa);
  // The lines of the texel grid would shimmer
  EXPECT_FALSE(
      featuresOf(kRaster, true, false, RenderOutput::ToneMapped, true, true)
          .taa);
  // These images would shake with the jitter
  for (const RenderOutput shown :
       {RenderOutput::Linear, RenderOutput::Denoised, RenderOutput::Normal,
        RenderOutput::DepthBuffer, RenderOutput::SkyLight})
    EXPECT_FALSE(featuresOf(kRaster, false, false, shown, true).taa);
}

TEST(CameraJitter, staysWithinThePixel)
{
  const glm::vec2 size(1637.0f, 907.0f);
  for (uint64_t frame = 0; frame < 16; ++frame)
  {
    EXPECT_EQ(computeCameraJitter(false, frame, size), glm::vec2(0.0f));

    // A pixel is 2 / size wide
    const glm::vec2 pixels =
        computeCameraJitter(true, frame, size) * size / 2.0f;
    EXPECT_LT(std::abs(pixels.x), 0.5f);
    EXPECT_LT(std::abs(pixels.y), 0.5f);
    EXPECT_NE(computeCameraJitter(true, frame, size),
              computeCameraJitter(true, frame + 1, size));
  }
}
