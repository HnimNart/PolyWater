#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <random>

#include "scene/lightmap/lightmap_cache.hpp"

/**********************************************************/
TEST(LightmapCache, RoundTripsHdrAndRejectsStaleAndCorruptData)
/**********************************************************/
{
  auto path = std::filesystem::temp_directory_path() /
              ("polywater-lightmap-" + std::to_string(std::random_device{}()));
  scene::LightmapCache cache;
  cache.fingerprint = std::string(32, 'a');
  cache.resolution = 16;
  cache.samples = 8;
  cache.bounces = 3;
  cache.maxIrradiance = 6.5f;
  cache.misEnabled = false;
  cache.padding = 2;
  scene::CachedLightmapMesh mesh;
  mesh.name = "mesh";
  mesh.uv.width = mesh.uv.height = 1;
  mesh.uv.vertices = {{{0, 0}, 0, 3}, {{1, 0}, 1, 3}, {{0, 1}, 2, 3}};
  mesh.uv.indices = {0, 1, 2};
  cache.meshes.push_back(mesh);
  scene::CachedLightmapInstance instance;
  instance.name = "instance";
  instance.meshName = mesh.name;
  instance.image.width = instance.image.height = 1;
  instance.image.format = core::ImageFormat::RGBA32_SFLOAT;
  instance.image.pixels.resize(16);
  const float pixel[4] = {2.0f, 4.0f, 1.0f, 1.0f};
  std::memcpy(instance.image.pixels.data(), pixel, sizeof(pixel));
  cache.instances.push_back(instance);

  scene::saveLightmapCache(path, cache);
  auto loaded = scene::loadLightmapCache(path, cache.fingerprint);
  ASSERT_TRUE(loaded);
  ASSERT_EQ(loaded->instances.size(), 1u);
  EXPECT_FLOAT_EQ(loaded->maxIrradiance, cache.maxIrradiance);
  ASSERT_TRUE(loaded->misEnabled.has_value());
  EXPECT_FALSE(*loaded->misEnabled);
  EXPECT_EQ(loaded->instances[0].image.pixels, instance.image.pixels);
  EXPECT_EQ(loaded->meshes[0].uv.indices, mesh.uv.indices);
  cache.misEnabled.reset();
  scene::saveLightmapCache(path, cache);
  loaded = scene::loadLightmapCache(path, cache.fingerprint);
  ASSERT_TRUE(loaded);
  EXPECT_FALSE(loaded->misEnabled.has_value());
  EXPECT_FALSE(scene::loadLightmapCache(path, std::string(32, 'b')));
  cache.meshes[0].uv.indices[0] = 9;
  EXPECT_THROW(scene::saveLightmapCache(path, cache), std::runtime_error);
  EXPECT_TRUE(scene::loadLightmapCache(path, cache.fingerprint));
  {
    std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
    f.seekg(-1, std::ios::end);
    char byte;
    f.get(byte);
    f.seekp(-1, std::ios::end);
    f.put(byte ^ 1);
  }
  EXPECT_THROW(scene::loadLightmapCache(path, cache.fingerprint),
               std::runtime_error);
  std::filesystem::remove(path);
}

/**********************************************************/
TEST(LightmapCache, UvsPersistWithoutABakeAndRejectStaleOrCorruptData)
/**********************************************************/
{
  auto path = std::filesystem::temp_directory_path() /
              ("polywater-uv-" + std::to_string(std::random_device{}()));
  scene::LightmapUvCache cache;
  cache.fingerprint = std::string(32, 'a');
  cache.resolution = 128;
  cache.padding = 4;
  scene::CachedLightmapMesh mesh;
  mesh.name = "mesh";
  mesh.uv.width = 64;
  mesh.uv.height = 32;
  mesh.uv.vertices = {{{0, 0}, 2, 3}, {{1, 0}, 0, 3}, {{0, 1}, 1, 3}};
  mesh.uv.indices = {0, 1, 2};
  cache.meshes.push_back(mesh);

  EXPECT_FALSE(scene::loadLightmapUvCache(path, cache.fingerprint));
  scene::saveLightmapUvCache(path, cache);
  const auto loaded = scene::loadLightmapUvCache(path, cache.fingerprint);
  ASSERT_TRUE(loaded);
  EXPECT_EQ(loaded->resolution, cache.resolution);
  EXPECT_EQ(loaded->padding, cache.padding);
  ASSERT_EQ(loaded->meshes.size(), 1u);
  EXPECT_EQ(loaded->meshes[0].name, mesh.name);
  EXPECT_EQ(loaded->meshes[0].uv.width, mesh.uv.width);
  EXPECT_EQ(loaded->meshes[0].uv.height, mesh.uv.height);
  EXPECT_EQ(loaded->meshes[0].uv.indices, mesh.uv.indices);
  ASSERT_EQ(loaded->meshes[0].uv.vertices.size(), mesh.uv.vertices.size());
  for (size_t i = 0; i < mesh.uv.vertices.size(); ++i)
  {
    EXPECT_EQ(loaded->meshes[0].uv.vertices[i].uv, mesh.uv.vertices[i].uv);
    EXPECT_EQ(loaded->meshes[0].uv.vertices[i].sourceVertex,
              mesh.uv.vertices[i].sourceVertex);
    EXPECT_EQ(loaded->meshes[0].uv.vertices[i].chart, mesh.uv.vertices[i].chart);
  }
  EXPECT_FALSE(scene::loadLightmapUvCache(path, std::string(32, 'b')));
  cache.meshes[0].uv.indices[0] = 9;
  EXPECT_THROW(scene::saveLightmapUvCache(path, cache), std::runtime_error);
  EXPECT_TRUE(scene::loadLightmapUvCache(path, cache.fingerprint));
  EXPECT_THROW(scene::loadLightmapCache(path, cache.fingerprint), std::runtime_error);
  {
    std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
    f.seekg(-1, std::ios::end);
    char byte;
    f.get(byte);
    f.seekp(-1, std::ios::end);
    f.put(byte ^ 1);
  }
  EXPECT_THROW(scene::loadLightmapUvCache(path, cache.fingerprint),
               std::runtime_error);
  std::filesystem::remove(path);
}

/**********************************************************/
TEST(LightmapCache, StaleFilesAreRejectedFromTheHeader)
/**********************************************************/
{
  auto path = std::filesystem::temp_directory_path() /
              ("polywater-stale-" + std::to_string(std::random_device{}()));
  scene::LightmapUvCache cache;
  cache.fingerprint = std::string(32, 'a');
  cache.resolution = 128;
  scene::CachedLightmapMesh mesh;
  mesh.name = "mesh";
  mesh.uv.width = mesh.uv.height = 1;
  mesh.uv.vertices = {{{0, 0}, 0, 0}, {{1, 0}, 1, 0}, {{0, 1}, 2, 0}};
  mesh.uv.indices = {0, 1, 2};
  cache.meshes.push_back(mesh);
  scene::saveLightmapUvCache(path, cache);

  // Without its content, only a file that is read any further is an error
  std::filesystem::resize_file(path, 60);
  EXPECT_FALSE(scene::loadLightmapUvCache(path, std::string(32, 'b')));
  EXPECT_THROW(scene::loadLightmapUvCache(path, cache.fingerprint),
               std::runtime_error);

  // A file of an older version is stale, not broken
  scene::saveLightmapUvCache(path, cache);
  {
    std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
    f.write("PWUVC01", 8);
  }
  EXPECT_FALSE(scene::loadLightmapUvCache(path, cache.fingerprint));
  std::filesystem::remove(path);
}
