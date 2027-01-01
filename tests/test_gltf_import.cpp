#include <gtest/gtest.h>
#include <unistd.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "core/path_utils.hpp"
#include "scene/resources/scene_resources.hpp"
#include "scene/scene_loader.hpp"
#include "scene/scene_manager.hpp"
#include "scene/scene_saver.hpp"

namespace
{

class NullDeviceAssets final : public IDeviceAssets
{
public:
  void deinit() override {}
  void beginUploading() override {}
  void endUploading() override {}
  TextureID reserveTextureSlot() override { return ++m_textures; }
  bool addAndUploadTexture(const core::Image&, TextureID&, bool) override
  {
    return true;
  }
  uint64_t getTextureHandle(TextureID) override { return 0; }
  bool destroyTexture(TextureID) override { return true; }
  BufferHandle upload(const std::span<const uint8_t>&) override
  {
    return {0x1000, 0};
  }
  void destroyBuffer(BufferID) override {}
  void linkMeshToBuffer(MeshID, BufferID) override {}
  void uploadSceneResoures(const std::vector<shaderio::MeshPrimitive>&,
                           const std::vector<shaderio::Instance>&,
                           const std::vector<shaderio::Material>&) override
  {
  }
  void update(const std::vector<shaderio::MeshPrimitive>&) override {}
  void queueInstances(const std::vector<shaderio::Instance>&) override {}
  void queueMaterials(const std::vector<shaderio::Material>&) override {}

private:
  TextureID m_textures = 0;
};

// Accessors 0 to 3 are the positions of triangles with the size 1 to 4, 4 is
// the index list 0, 2, 1 and 5 has two indices.
/**********************************************************/
std::string gltfWithMeshes(const std::string& meshes)
/**********************************************************/
{
  return R"({"asset":{"version":"2.0"},
"buffers":[{"uri":"triangles.bin","byteLength":150}],
"bufferViews":[{"buffer":0,"byteLength":144},
{"buffer":0,"byteOffset":144,"byteLength":6}],
"accessors":[
{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
{"bufferView":0,"byteOffset":36,"componentType":5126,"count":3,"type":"VEC3"},
{"bufferView":0,"byteOffset":72,"componentType":5126,"count":3,"type":"VEC3"},
{"bufferView":0,"byteOffset":108,"componentType":5126,"count":3,"type":"VEC3"},
{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},
{"bufferView":1,"componentType":5123,"count":2,"type":"SCALAR"}],
"meshes":[)" +
         meshes + "]}";
}

class GltfImport : public ::testing::Test
{
protected:
  /**********************************************************/
  void SetUp() override
  /**********************************************************/
  {
    m_prefix = "polywater_gltf_" + std::to_string(getpid()) + "_";
    m_directory = std::filesystem::temp_directory_path() / (m_prefix + "files");
    std::filesystem::create_directories(m_directory);

    std::ofstream bin(m_directory / "triangles.bin", std::ios::binary);
    for (int i = 1; i <= 4; ++i)
    {
      const auto size = static_cast<float>(i);
      const float positions[] = {0, 0, 0, size, 0, 0, 0, size, 0};
      bin.write(reinterpret_cast<const char*>(positions), sizeof(positions));
    }
    const uint16_t indices[] = {0, 2, 1};
    bin.write(reinterpret_cast<const char*>(indices), sizeof(indices));
  }

  /**********************************************************/
  void TearDown() override
  /**********************************************************/
  {
    std::error_code ec;
    std::filesystem::remove_all(m_directory, ec);
    for (const auto& entry :
         std::filesystem::directory_iterator(core::getCacheDir(), ec))
    {
      if (entry.path().filename().string().starts_with(m_prefix))
        std::filesystem::remove(entry.path(), ec);
    }
  }

  /**********************************************************/
  std::string writeModel(const std::string& name, const std::string& gltf)
  /**********************************************************/
  {
    const auto path = m_directory / (m_prefix + name + ".gltf");
    std::ofstream(path) << gltf;
    return path.string();
  }

  // The size of the triangle that the mesh with this name has
  /**********************************************************/
  static float triangleSize(const scene::SceneResourcesManager& resources,
                            const std::string& name)
  /**********************************************************/
  {
    const auto& mesh =
        resources.getMeshFromIdx(resources.getMeshIDFromName(name));
    return mesh.bbox.max.x;
  }

  std::string m_prefix;
  std::filesystem::path m_directory;
};

}  // namespace

// -----------------------------------------------------------------------
// Primitives
// -----------------------------------------------------------------------
TEST_F(GltfImport, givesEachPrimitiveItsOwnMesh)
{
  const auto path = writeModel("primitives", gltfWithMeshes(R"(
{"name":"wall","primitives":[{"attributes":{"POSITION":0},"indices":4},
{"attributes":{"POSITION":1}}]},
{"name":"roof","primitives":[{"attributes":{"POSITION":2},"indices":4}]},
{"primitives":[{"attributes":{"POSITION":3},"indices":4}]})"));
  scene::SceneResourcesManager resources;
  resources.init(std::make_shared<NullDeviceAssets>());
  EXPECT_EQ(resources.loadModel(path, "model").size(), 4u);
  resources.finalizeSceneResources();

  ASSERT_EQ(resources.getMeshes().size(), 4u);
  ASSERT_EQ(resources.meshMap().size(), 4u);
  EXPECT_FLOAT_EQ(triangleSize(resources, "wall"), 1.0f);
  EXPECT_FLOAT_EQ(triangleSize(resources, "wall_primitive1"), 2.0f);
  EXPECT_FLOAT_EQ(triangleSize(resources, "roof"), 3.0f);
  EXPECT_FLOAT_EQ(triangleSize(resources, "model_2"), 4.0f);
  for (const auto& mesh : resources.getMeshes())
  {
    EXPECT_EQ(mesh.triMesh.indices.count, 3u);  // Also without indices
  }
}

TEST_F(GltfImport, skipsOtherPrimitivesWithoutMovingTheRest)
{
  const auto path = writeModel("skipped", gltfWithMeshes(R"(
{"name":"lines","primitives":[{"attributes":{"POSITION":0},"mode":1}]},
{"name":"mixed","primitives":[
{"attributes":{"POSITION":0},"indices":4,"mode":5},
{"attributes":{"POSITION":1},"indices":5},
{"attributes":{"NORMAL":1}},
{"attributes":{"POSITION":2}}]},
{"name":"last","primitives":[{"attributes":{"POSITION":3}}]})"));
  scene::SceneResourcesManager resources;
  resources.init(std::make_shared<NullDeviceAssets>());
  EXPECT_EQ(resources.loadModel(path).size(), 2u);
  resources.finalizeSceneResources();

  ASSERT_EQ(resources.meshMap().size(), 2u);
  EXPECT_FLOAT_EQ(triangleSize(resources, "mixed"), 3.0f);
  EXPECT_FLOAT_EQ(triangleSize(resources, "last"), 4.0f);
}

TEST_F(GltfImport, loadsNothingWithoutTriangles)
{
  const auto path = writeModel(
      "points",
      gltfWithMeshes(
          R"({"primitives":[{"attributes":{"POSITION":0},"mode":0}]})"));
  scene::SceneResourcesManager resources;
  resources.init(std::make_shared<NullDeviceAssets>());
  EXPECT_TRUE(resources.loadModel(path).empty());
  resources.finalizeSceneResources();
  EXPECT_TRUE(resources.meshMap().empty());
  EXPECT_TRUE(resources.meshSourcePaths().empty());
}

TEST_F(GltfImport, keepsMeshNamesOfSavedScenes)
{
  // Both files have a mesh with the same name, and the second file comes first
  // in the alphabet
  const auto first =
      writeModel("b", gltfWithMeshes(R"({"name":"part","primitives":[
{"attributes":{"POSITION":0}},{"attributes":{"POSITION":1}}]})"));
  const auto second =
      writeModel("a", gltfWithMeshes(R"({"name":"part","primitives":[
{"attributes":{"POSITION":2}},{"attributes":{"POSITION":3}}]})"));
  scene::SceneResourcesManager resources;
  resources.init(std::make_shared<NullDeviceAssets>());
  resources.loadModel(first);
  resources.loadModel(second);
  resources.finalizeSceneResources();
  EXPECT_FLOAT_EQ(triangleSize(resources, "part"), 1.0f);

  const auto file = (m_directory / "scene.json").string();
  core::CameraManipulator camera;
  ASSERT_TRUE(scene::SceneSaver().save(file, {}, resources, camera));
  scene::SceneDefinition saved;
  ASSERT_TRUE(scene::SceneLoader().load(file, saved));
  scene::SceneManager loaded(std::make_shared<NullDeviceAssets>());
  loaded.buildSceneFromDefinition(saved, {""});
  auto& reloaded = loaded.sceneResourceManager();
  reloaded.finalizeSceneResources();

  EXPECT_EQ(reloaded.meshMap(), resources.meshMap());
  for (const auto& [name, id] : resources.meshMap())
  {
    EXPECT_FLOAT_EQ(triangleSize(reloaded, name),
                    triangleSize(resources, name));
  }
}
