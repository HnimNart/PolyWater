#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <string_view>

#include "backend/vulkan/compiler/shader_cache.hpp"
#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "core/path_utils.hpp"

TEST(ShaderCompilerTest, TracksTransitiveIncludesForPersistentCache)
{
  const auto dir =
      std::filesystem::temp_directory_path() /
      ("polywater-slang-test-" + std::to_string(std::random_device{}()));
  ASSERT_TRUE(std::filesystem::create_directories(dir));
  const auto source = dir / "test.slang";
  const auto common = dir / "common.slang";
  const auto nested = dir / "nested.slang";
  std::ofstream(nested) << "float value() { return 1.0; }\n";
  std::ofstream(common) << "#include \"nested.slang\"\n";
  std::ofstream(source) << "#include \"common.slang\"\n"
                           "[shader(\"compute\")]\n"
                           "[numthreads(1,1,1)]\n"
                           "void main() { float x = value(); }\n";

  detail::VulkanSlangCompiler compiler;
  compiler.addSearchPaths({dir});
  compiler.defaultTarget();
  compiler.defaultOptions();
  ASSERT_TRUE(compiler.compileFile(source));
  auto dependencies = compiler.getDependencies();
  for (const auto& dependency : dependencies)
    EXPECT_TRUE(std::filesystem::exists(dependency)) << dependency;
  dependencies.push_back(source);
  vkb::ShaderCache cache(dir / "cache");
  std::span<const uint32_t> code(compiler.getSpirv(),
                                 compiler.getSpirvSize() / sizeof(uint32_t));
  ASSERT_TRUE(cache.store("test", dependencies, code));
  std::vector<uint32_t> loaded;
  EXPECT_TRUE(cache.load("test", loaded));
  std::ofstream(nested) << "float value() { return 2.0; }\n";
  EXPECT_FALSE(cache.load("test", loaded));
  std::filesystem::remove_all(dir);
}

TEST(ShaderCompilerTest, CompilesAndCachesRendererShader)
{
  const auto dir =
      std::filesystem::temp_directory_path() /
      ("polywater-slang-test-" + std::to_string(std::random_device{}()));
  ASSERT_TRUE(std::filesystem::create_directories(dir));
  detail::VulkanSlangCompiler compiler;
  const auto shaderDirs = core::getShaderDirs();
  compiler.addSearchPaths(shaderDirs);
  compiler.defaultTarget();
  compiler.defaultOptions();
  const auto source = core::findFile("tonemapper.slang", shaderDirs);
  ASSERT_FALSE(source.empty());
  ASSERT_TRUE(compiler.compileFile(source));
  auto dependencies = compiler.getDependencies();
  dependencies.push_back(source);
  vkb::ShaderCache cache(dir);
  std::span<const uint32_t> code(compiler.getSpirv(),
                                 compiler.getSpirvSize() / sizeof(uint32_t));
  ASSERT_TRUE(cache.store("renderer", dependencies, code));
  std::vector<uint32_t> loaded;
  EXPECT_TRUE(cache.load("renderer", loaded));
  std::filesystem::remove_all(dir);
}

TEST(ShaderCompilerTest, CompilesPathTracingMisShaders)
{
  detail::VulkanSlangCompiler compiler;
  const auto shaderDirs = core::getShaderDirs();
  compiler.addSearchPaths(shaderDirs);
  compiler.defaultTarget();
  compiler.defaultOptions();
  for (const char* name : {"pathtracing.slang", "bake_lightmap.slang",
                           "diffuse.slang", "gltf.slang", "emissive.slang",
                           "miss.slang", "shadow_miss.slang", "mirror.slang",
                           "dielectric.slang", "volumetric.slang",
                           "cutout.slang"})
  {
    const auto source = core::findFile(name, shaderDirs);
    ASSERT_FALSE(source.empty()) << name;
    EXPECT_TRUE(compiler.compileFile(source)) << name;
  }
}

TEST(ShaderCompilerTest, CompilesShadowDenoiseShaders)
{
  detail::VulkanSlangCompiler compiler;
  compiler.addSearchPaths(core::getShaderDirs());
  compiler.defaultTarget();
  compiler.defaultOptions();
  const auto compiles = [&](const char* name)
  {
    const auto source = core::findFile(name, core::getShaderDirs());
    return !source.empty() && compiler.compileFile(source);
  };
  EXPECT_TRUE(compiles("shadow_denoise.slang"));

  ASSERT_TRUE(compiles("scene_fragment.slang"));
  const std::string_view code(
      reinterpret_cast<const char*>(compiler.getSpirv()),
      compiler.getSpirvSize());
  // Entry point names end with a null character
  using namespace std::string_view_literals;
  EXPECT_NE(code.find("fragmentMain\0"sv), std::string_view::npos);
  EXPECT_NE(code.find("fragmentMainSplit\0"sv), std::string_view::npos);
  EXPECT_NE(code.find("fragmentCutout\0"sv), std::string_view::npos);
  EXPECT_NE(code.find("fragmentCutoutSplit\0"sv), std::string_view::npos);
}

TEST(ShaderCompilerTest, CompilesTaaShader)
{
  detail::VulkanSlangCompiler compiler;
  compiler.addSearchPaths(core::getShaderDirs());
  compiler.defaultTarget();
  compiler.defaultOptions();
  const auto source = core::findFile("taa.slang", core::getShaderDirs());
  ASSERT_FALSE(source.empty());
  EXPECT_TRUE(compiler.compileFile(source));
}

TEST(ShaderCompilerTest, CompilesSkySamplers)
{
  const auto dir =
      std::filesystem::temp_directory_path() /
      ("polywater-slang-test-" + std::to_string(std::random_device{}()));
  ASSERT_TRUE(std::filesystem::create_directories(dir));
  const auto source = dir / "sky_samplers.slang";
  std::ofstream(source) << R"(
#include "include/light/simple_sky.h.slang"
#include "include/light/physical_sky.h.slang"
RWStructuredBuffer<float4> output;
[shader("compute")]
[numthreads(1,1,1)]
void main()
{
  SkySimpleParameters simpleParams = {};
  SkyPhysicalParameters physicalParams = {};
  SimpleSkySampler simple = SimpleSkySampler(simpleParams);
  PhysicalSkySampler physical = PhysicalSkySampler(physicalParams);
  float3 origin = float3(0.0f);
  float3 direction = float3(0.0f, 1.0f, 0.0f);
  float2 randomSample = float2(0.25f, 0.5f);
  LightSample a = simple.sample(origin, randomSample);
  LightSample b = physical.sample(origin, randomSample);
  LightSample c = simple.eval(origin, direction);
  LightSample d = physical.eval(origin, direction);
  output[0] = float4(a.color + b.color + c.color + d.color,
                     simple.pdf(direction) + physical.pdf(direction));
}
)";

  detail::VulkanSlangCompiler compiler;
  compiler.addSearchPaths(core::getShaderDirs());
  compiler.defaultTarget();
  compiler.defaultOptions();
  EXPECT_TRUE(compiler.compileFile(source));
  for (const char* name : {"sky_simple.slang", "scene_fragment.slang"})
  {
    const auto shader = core::findFile(name, core::getShaderDirs());
    ASSERT_FALSE(shader.empty()) << name;
    EXPECT_TRUE(compiler.compileFile(shader)) << name;
  }
  std::filesystem::remove(source);
  std::filesystem::remove(dir);
}

TEST(ShaderCompilerTest, RendererReusesAndInvalidatesDiskCache)
{
  const auto dir =
      std::filesystem::temp_directory_path() /
      ("polywater-slang-test-" + std::to_string(std::random_device{}()));
  ASSERT_TRUE(std::filesystem::create_directories(dir));
  const auto cacheDir = dir / "cache";
  const auto include = dir / "common.slang";
  std::ofstream(include) << "float value() { return 1.0; }\n";
  std::ofstream(dir / "test.slang") << "#include \"common.slang\"\n"
                                       "RWStructuredBuffer<float> output;\n"
                                       "[shader(\"compute\")]\n"
                                       "[numthreads(1,1,1)]\n"
                                       "void main() { output[0] = value(); }\n";

  auto& compiler = vkb::VulkanSlangCompiler::instance();
  compiler.init({dir}, cacheDir);
  ASSERT_GT(compiler.compile("test.slang").codeSize, 0);
  const auto cacheFile = std::filesystem::directory_iterator(cacheDir)->path();
  const auto oldTime =
      std::filesystem::file_time_type::clock::now() - std::chrono::hours(1);
  std::filesystem::last_write_time(cacheFile, oldTime);

  compiler.clearCache();
  ASSERT_GT(compiler.compile("test.slang").codeSize, 0);
  EXPECT_EQ(std::filesystem::last_write_time(cacheFile), oldTime);

  std::ofstream(include) << "float value() { return 2.0; }\n";
  compiler.clearCache();
  ASSERT_GT(compiler.compile("test.slang").codeSize, 0);
  EXPECT_NE(std::filesystem::last_write_time(cacheFile), oldTime);

  std::filesystem::last_write_time(cacheFile, oldTime);
  ASSERT_GT(compiler.compile("test.slang", {}, false).codeSize, 0);
  EXPECT_NE(std::filesystem::last_write_time(cacheFile), oldTime);

  compiler.clearCache();
  std::filesystem::remove_all(dir);
}
