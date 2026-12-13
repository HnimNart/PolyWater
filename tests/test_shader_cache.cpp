#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>

#include "backend/vulkan/compiler/shader_cache.hpp"

namespace
{
class ShaderCacheTest : public ::testing::Test
{
protected:
  void SetUp() override
  {
    directory =
        std::filesystem::temp_directory_path() /
        ("polywater-shader-test-" + std::to_string(std::random_device{}()));
    ASSERT_TRUE(std::filesystem::create_directories(directory));
    source = directory / "shader.slang";
    include = directory / "include.slang";
    write(source, "shader");
    write(include, "include");
  }

  void TearDown() override { std::filesystem::remove_all(directory); }

  void write(const std::filesystem::path& path, const char* text)
  {
    std::ofstream file(path);
    file << text;
    ASSERT_TRUE(file.good());
  }

  std::filesystem::path directory, source, include;
  const std::vector<uint32_t> code{0x07230203, 1, 2, 3, 4};
};

TEST_F(ShaderCacheTest, ReusesOnlyMatchingDependenciesAndConfiguration)
{
  vkb::ShaderCache cache(directory / "cache");
  std::vector<uint32_t> loaded;
  ASSERT_TRUE(cache.store("compiler-1", {source, include}, code));
  ASSERT_TRUE(cache.load("compiler-1", loaded));
  EXPECT_EQ(loaded, code);
  EXPECT_FALSE(cache.load("compiler-2", loaded));

  write(include, "changed");
  EXPECT_FALSE(cache.load("compiler-1", loaded));
  ASSERT_TRUE(cache.store("compiler-1", {source, include}, code));
  write(source, "changed");
  EXPECT_FALSE(cache.load("compiler-1", loaded));
  ASSERT_TRUE(cache.store("compiler-1", {source, include}, code));
  std::filesystem::remove(include);
  EXPECT_FALSE(cache.load("compiler-1", loaded));
}

TEST_F(ShaderCacheTest, RejectsCorruptCacheAndMissingDependencies)
{
  vkb::ShaderCache cache(directory / "cache");
  std::vector<uint32_t> loaded;
  EXPECT_FALSE(cache.store("key", {directory / "missing"}, code));
  ASSERT_TRUE(cache.store("key", {source}, code));
  const auto file =
      std::filesystem::directory_iterator(directory / "cache")->path();
  std::ofstream(file, std::ios::binary | std::ios::trunc) << "broken";
  EXPECT_FALSE(cache.load("key", loaded));
}
}  // namespace
