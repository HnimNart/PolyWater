#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "scene/models/gltf_utils.hpp"
#include "scene/models/mesh_cache.hpp"
#include "scene/models/optimizer.hpp"

namespace
{

// Byte offsets in the header of a .meshcache file
constexpr size_t kVersionOffset = 4;
constexpr size_t kMeshletSizeOffset = 8;
constexpr size_t kMaxVerticesOffset = 12;
constexpr size_t kMaxTrianglesOffset = 16;
constexpr size_t kConeWeightOffset = 20;
constexpr size_t kVertexCountOffset = 36;
constexpr size_t kHeaderSize = 72;

/**********************************************************/
// A wavy grid, large enough for several meshlets
scene::ObjMesh makeGrid(uint32_t size, float height)
/**********************************************************/
{
  scene::ObjMesh result{};
  for (uint32_t y = 0; y <= size; ++y)
  {
    for (uint32_t x = 0; x <= size; ++x)
    {
      core::PrimitiveVertex vertex{};
      vertex.pos = {float(x), float(y), height * std::sin(float(x + y))};
      vertex.nrm = {0.0f, 0.0f, 1.0f};
      vertex.tex = {float(x) / float(size), float(y) / float(size)};
      result.mesh.vertices.push_back(vertex);
    }
  }
  for (uint32_t y = 0; y < size; ++y)
  {
    for (uint32_t x = 0; x < size; ++x)
    {
      const uint32_t i = y * (size + 1) + x;
      result.mesh.triangles.push_back({{i, i + 1, i + size + 1}});
      result.mesh.triangles.push_back({{i + 1, i + size + 2, i + size + 1}});
    }
  }
  return result;
}

/**********************************************************/
std::vector<char> readFile(const std::filesystem::path& path)
/**********************************************************/
{
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}

/**********************************************************/
void writeFile(const std::filesystem::path& path, const std::vector<char>& data)
/**********************************************************/
{
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(data.data(), static_cast<std::streamsize>(data.size()));
  ASSERT_TRUE(file.good());
}

/**********************************************************/
void appendUint(std::vector<char>& data, uint32_t value)
/**********************************************************/
{
  const char* bytes = reinterpret_cast<const char*>(&value);
  data.insert(data.end(), bytes, bytes + sizeof(value));
}

/**********************************************************/
void expectSamePayload(const scene::OptimizedPayload& actual,
                       const scene::OptimizedPayload& expected)
/**********************************************************/
{
  EXPECT_TRUE(actual.rawBuffer == expected.rawBuffer);
  ASSERT_EQ(actual.primitives.size(), expected.primitives.size());
  EXPECT_EQ(
      std::memcmp(actual.primitives.data(), expected.primitives.data(),
                  expected.primitives.size() * sizeof(shaderio::MeshPrimitive)),
      0);
}

class MeshCache : public testing::Test
{
protected:
  /**********************************************************/
  void SetUp() override
  /**********************************************************/
  {
    m_directory =
        std::filesystem::temp_directory_path() /
        ("polywater-mesh-cache-" + std::to_string(std::random_device{}()));
    m_meshes = {makeGrid(20, 0.5f), makeGrid(7, 2.0f)};
  }

  /**********************************************************/
  void TearDown() override
  /**********************************************************/
  {
    std::error_code error;
    std::filesystem::remove_all(m_directory, error);
  }

  /**********************************************************/
  [[nodiscard]] scene::OptimizedPayload load() const
  /**********************************************************/
  {
    return scene::processAndOptimizeObj("grid", m_meshes, m_directory,
                                        m_sources);
  }

  /**********************************************************/
  [[nodiscard]] std::filesystem::path cacheFile(size_t index) const
  /**********************************************************/
  {
    return m_directory / ("grid_obj_p" + std::to_string(index) + ".meshcache");
  }

  /**********************************************************/
  // Puts data in place of the first cache file, and checks that the next load
  // rebuilds the mesh and restores the file.
  void expectRebuilt(const std::vector<char>& data) const
  /**********************************************************/
  {
    const auto expected = load();
    const auto validFile = readFile(cacheFile(0));
    ASSERT_GT(validFile.size(), kHeaderSize);
    ASSERT_NE(data, validFile);

    writeFile(cacheFile(0), data);
    expectSamePayload(load(), expected);
    EXPECT_TRUE(readFile(cacheFile(0)) == validFile);
    expectSamePayload(load(), expected);
  }

  std::filesystem::path m_directory;
  std::vector<scene::ObjMesh> m_meshes;
  std::vector<scene::SourceStamp> m_sources = {{100, 1}, {200, 2}};
};

}  // namespace

// -----------------------------------------------------------------------
// Valid files
// -----------------------------------------------------------------------

/**********************************************************/
TEST_F(MeshCache, coldAndWarmLoadsAreIdentical)
/**********************************************************/
{
  const auto cold = load();
  ASSERT_EQ(cold.primitives.size(), 2u);
  EXPECT_GT(cold.primitives[0].meshlet.meshlets.count, 1u);

  // Only the finished files may be left, no temporary ones
  size_t files = 0;
  for ([[maybe_unused]] const auto& entry :
       std::filesystem::directory_iterator(m_directory))
    ++files;
  EXPECT_EQ(files, 2u);

  expectSamePayload(load(), cold);
}

/**********************************************************/
TEST_F(MeshCache, warmLoadUsesTheCachedData)
/**********************************************************/
{
  const auto cold = load();
  // The source stamps are the same, so a hit ignores the changed meshes
  for (auto& mesh : m_meshes)
    mesh = makeGrid(3, 1.0f);
  expectSamePayload(load(), cold);
}

/**********************************************************/
TEST_F(MeshCache, skipsPrimitivesWithoutMeshlets)
/**********************************************************/
{
  const auto expected = load();
  std::filesystem::remove_all(m_directory);
  m_meshes.insert(m_meshes.begin() + 1, scene::ObjMesh{});

  expectSamePayload(load(), expected);
  EXPECT_TRUE(std::filesystem::exists(cacheFile(1)));
  expectSamePayload(load(), expected);
}

// -----------------------------------------------------------------------
// Files that must be rebuilt
// -----------------------------------------------------------------------

/**********************************************************/
TEST_F(MeshCache, rebuildsOldFormat)
/**********************************************************/
{
  // Flags, stride, position offset, vertex count, index count, then the data.
  // This is a valid old file with a different mesh, so using it would show.
  std::vector<char> data;
  for (uint32_t value : {3u, 32u, 0u, 3u, 3u})
    appendUint(data, value);
  data.resize(data.size() + size_t(3) * 32);
  for (uint32_t index : {0u, 1u, 2u})
    appendUint(data, index);
  expectRebuilt(data);
}

/**********************************************************/
TEST_F(MeshCache, rebuildsTruncatedFile)
/**********************************************************/
{
  (void) load();
  const auto valid = readFile(cacheFile(0));
  for (size_t size : {size_t(0), size_t(3), kHeaderSize - 1, kHeaderSize,
                      valid.size() / 2, valid.size() - 1})
  {
    SCOPED_TRACE(size);
    expectRebuilt({valid.begin(), valid.begin() + std::ptrdiff_t(size)});
  }
}

/**********************************************************/
TEST_F(MeshCache, rebuildsOtherVersionOrMeshletSettings)
/**********************************************************/
{
  (void) load();
  const auto valid = readFile(cacheFile(0));
  for (size_t offset : {kVersionOffset, kMeshletSizeOffset, kMaxVerticesOffset,
                        kMaxTrianglesOffset, kConeWeightOffset})
  {
    SCOPED_TRACE(offset);
    auto data = valid;
    data[offset + 2] ^= 0x40;
    expectRebuilt(data);
  }
}

/**********************************************************/
TEST_F(MeshCache, rebuildsCorruptFile)
/**********************************************************/
{
  (void) load();
  const auto valid = readFile(cacheFile(0));

  // Counts far beyond the file size must not be allocated
  for (size_t i = 0; i < 6; ++i)
  {
    SCOPED_TRACE(i);
    auto data = valid;
    std::memset(&data[kVertexCountOffset + i * sizeof(uint32_t)], 0xFF,
                sizeof(uint32_t));
    expectRebuilt(data);
  }

  // Damage that leaves all sizes intact
  for (size_t offset : {kHeaderSize, valid.size() / 2, valid.size() - 1})
  {
    SCOPED_TRACE(offset);
    auto data = valid;
    data[offset] ^= 0x01;
    expectRebuilt(data);
  }

  auto data = valid;
  data.push_back(0);
  expectRebuilt(data);
}

// -----------------------------------------------------------------------
// Changed source files
// -----------------------------------------------------------------------

/**********************************************************/
TEST_F(MeshCache, rebuildsForOtherSourceStamps)
/**********************************************************/
{
  const auto original = m_sources;
  const std::vector<std::vector<scene::SourceStamp>> changes = {
      {{101, 1}, {200, 2}},
      {{100, 3}, {200, 2}},
      {{100, 1}, {201, 2}},
      {{100, 1}, {200, 1}},
      {{100, 1}},
      {{100, 1}, {200, 2}, {0, 0}},
      {}};
  for (size_t i = 0; i < changes.size(); ++i)
  {
    SCOPED_TRACE(i);
    m_sources = original;
    m_meshes = {makeGrid(20, 0.5f)};
    const auto before = load();

    m_sources = changes[i];
    m_meshes = {makeGrid(20, 0.75f)};
    const auto after = load();
    EXPECT_FALSE(after.rawBuffer == before.rawBuffer);
    expectSamePayload(load(), after);
  }
}

/**********************************************************/
TEST_F(MeshCache, doesNotCacheWithoutSourceFile)
/**********************************************************/
{
  m_sources = {scene::stampSourceFile(m_directory / "missing.obj")};
  EXPECT_EQ(load().primitives.size(), 2u);
  EXPECT_FALSE(std::filesystem::exists(cacheFile(0)));
}

/**********************************************************/
TEST_F(MeshCache, rebuildsWhenGltfOrBinFileChanges)
/**********************************************************/
{
  const auto source = m_directory / "source";
  std::filesystem::create_directories(source);
  const auto gltfPath = source / "model.gltf";
  const auto binPath = source / "my data.bin";
  const std::string gltf = R"({"asset":{"version":"2.0"},
"buffers":[{"uri":"my%20data.bin","byteLength":42}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},
{"buffer":0,"byteOffset":36,"byteLength":6}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
"min":[0,0,0],"max":[9,9,9]},
{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}]})";
  auto writeBin = [&](float size)
  {
    const float positions[] = {0, 0, 0, size, 0, 0, 0, size, 0};
    const uint16_t indices[] = {0, 1, 2};
    std::vector<char> data(42);
    std::memcpy(data.data(), positions, sizeof(positions));
    std::memcpy(data.data() + sizeof(positions), indices, sizeof(indices));
    writeFile(binPath, data);
  };
  auto loadFiles = [&](const std::filesystem::path& cache)
  {
    std::vector<scene::SourceStamp> sources = {
        scene::stampSourceFile(gltfPath)};
    const auto model = scene::loadModel(gltfPath);
    const auto files = scene::getBufferFiles(model, gltfPath);
    EXPECT_EQ(files, std::vector<std::filesystem::path>{binPath});
    for (const auto& file : files)
      sources.push_back(scene::stampSourceFile(file));
    return scene::processAndOptimizeGltf("model", model, cache, sources);
  };

  writeFile(gltfPath, {gltf.begin(), gltf.end()});
  writeBin(1.0f);
  const auto time = std::filesystem::last_write_time(binPath);
  const auto first = loadFiles(m_directory);
  ASSERT_EQ(first.primitives.size(), 1u);

  // Same size, so only the modification time tells the files apart
  writeBin(5.0f);
  std::filesystem::last_write_time(binPath, time + std::chrono::seconds(2));
  const auto second = loadFiles(m_directory);
  EXPECT_FALSE(second.rawBuffer == first.rawBuffer);
  expectSamePayload(second, loadFiles(m_directory / "fresh"));

  // Same modification time, so only the size tells the files apart
  const auto cached = readFile(m_directory / "model0.meshcache");
  const auto gltfTime = std::filesystem::last_write_time(gltfPath);
  const std::string longer = gltf + "\n";
  writeFile(gltfPath, {longer.begin(), longer.end()});
  std::filesystem::last_write_time(gltfPath, gltfTime);
  expectSamePayload(loadFiles(m_directory), second);
  EXPECT_FALSE(readFile(m_directory / "model0.meshcache") == cached);
}
