#include <gtest/gtest.h>
#include <unistd.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "core/path_utils.hpp"
#include "scene/models/gltf_import.hpp"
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

// A PNG with one pixel, and the color 10, 20, 30
constexpr const char* kPixelPng =
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGPgEpEDAABoAD"
    "1UCKP3AAAAAElFTkSuQmCC";

/**********************************************************/
std::string gltfWithContents()
/**********************************************************/
{
  std::string gltf = gltfWithMeshes(R"(
{"name":"wall","primitives":[{"attributes":{"POSITION":0},"material":0},
{"attributes":{"POSITION":1}}]},
{"primitives":[{"attributes":{"POSITION":2},"material":1}]})");
  gltf.pop_back();
  return gltf + R"(,
"scene":1,"scenes":[{"nodes":[1]},{"nodes":[0,2,3,4]}],
"nodes":[
{"translation":[10,0,0],"scale":[2,2,2],"children":[1]},
{"name":"left","mesh":0,"scale":[2,1,1],
"rotation":[0,0,0.70710678118654752,0.70710678118654752]},
{"name":"roof","mesh":1,"matrix":[-1,0,0,0,0,1,0,0,0,0,1,0,0,0,5,1]},
{"name":"sheared","mesh":1,"matrix":[1,0,0,0,0.5,1,0,0,0,0,1,0,0,0,0,1]},
{"name":"nothing","mesh":1,"scale":[0,1,1]}],
"images":[{"name":"paint","uri":"data:image/png;base64,)" +
         kPixelPng + R"("},{"uri":"outside.png"},{"uri":"missing.png"}],
"textures":[{"source":0},{"source":1},{"source":2}],
"materials":[
{"name":"painted","alphaMode":"MASK","alphaCutoff":0.25,
"emissiveFactor":[1,0,0.5],"normalTexture":{"index":0,"scale":2},
"occlusionTexture":{"index":1},"pbrMetallicRoughness":{
"baseColorFactor":[0.5,0.25,1,1],"metallicFactor":0.75,"roughnessFactor":0.5,
"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":1}}},
{"name":"glass","alphaMode":"BLEND","emissiveFactor":[1,1,1],
"emissiveTexture":{"index":1},"pbrMetallicRoughness":{
"baseColorTexture":{"index":2}}}]})";
}

/**********************************************************/
void expectNear(const glm::vec3& actual, const glm::vec3& expected)
/**********************************************************/
{
  EXPECT_LT(glm::distance(actual, expected), 1e-4f)
      << actual.x << " " << actual.y << " " << actual.z;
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

    const std::string outside = m_prefix + "outside.png";
    std::vector<unsigned char> png;
    std::string mimeType;
    tinygltf::DecodeDataURI(
        &png, mimeType, std::string("data:image/png;base64,") + kPixelPng, 0,
        false);
    std::ofstream(m_directory / outside, std::ios::binary)
        .write(reinterpret_cast<const char*>(png.data()),
               static_cast<std::streamsize>(png.size()));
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
    std::string text = gltf;
    if (const size_t file = text.find("outside.png"); file != text.npos)
      text.insert(file, m_prefix);
    std::ofstream(path) << text;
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

  /**********************************************************/
  static const shaderio::Instance&
  instance(const scene::SceneResourcesManager& resources,
           const std::string& name)
  /**********************************************************/
  {
    return resources.getInstances()[resources.instanceMap().at(name)];
  }

  /**********************************************************/
  void saveAndLoad(const scene::SceneResourcesManager& resources,
                   scene::SceneManager& loaded) const
  /**********************************************************/
  {
    const auto file = (m_directory / "scene.json").string();
    core::CameraManipulator camera;
    ASSERT_TRUE(scene::SceneSaver::save(file, {}, resources, camera));
    scene::SceneDefinition saved;
    ASSERT_TRUE(scene::SceneLoader::load(file, saved));
    loaded.buildSceneFromDefinition(saved, {""});
    loaded.sceneResourceManager().finalizeSceneResources();
  }

  /**********************************************************/
  scene::SceneDefinition loadJson(const std::string& json,
                                  scene::SceneManager& loaded) const
  /**********************************************************/
  {
    const auto file = (m_directory / "written.json").string();
    std::ofstream(file) << json;
    scene::SceneDefinition definition;
    EXPECT_TRUE(scene::SceneLoader::load(file, definition));
    loaded.buildSceneFromDefinition(definition, {""});
    loaded.sceneResourceManager().finalizeSceneResources();
    return definition;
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

  scene::SceneManager loaded(std::make_shared<NullDeviceAssets>());
  saveAndLoad(resources, loaded);
  const auto& reloaded = loaded.sceneResourceManager();

  EXPECT_EQ(reloaded.meshMap(), resources.meshMap());
  for (const auto& [name, id] : resources.meshMap())
  {
    EXPECT_FLOAT_EQ(triangleSize(reloaded, name),
                    triangleSize(resources, name));
  }
}

// -----------------------------------------------------------------------
// Materials, textures and instances
// -----------------------------------------------------------------------
TEST_F(GltfImport, addsTheContentsOfAnOpenedModel)
{
  const auto path = writeModel("contents", gltfWithContents());
  scene::SceneResourcesManager resources;
  resources.init(std::make_shared<NullDeviceAssets>());
  resources.loadModel(path, "model", true);
  resources.finalizeSceneResources();

  // The last material is for the primitive without one
  ASSERT_EQ(resources.getMaterials().size(), 3u);
  const auto& painted = *resources.getMaterialFromName("painted");
  EXPECT_EQ(painted.baseColorFactor, glm::vec4(0.5f, 0.25f, 1.0f, 1.0f));
  EXPECT_FLOAT_EQ(painted.metallicFactor, 0.75f);
  EXPECT_FLOAT_EQ(painted.roughnessFactor, 0.5f);
  EXPECT_FLOAT_EQ(painted.normalScale, 2.0f);
  EXPECT_EQ(painted.emission, glm::vec3(1.0f, 0.0f, 0.5f));
  EXPECT_FLOAT_EQ(painted.alphaCutoff, 0.25f);
  const auto& textures = resources.textureMap();
  ASSERT_EQ(textures.size(), 3u);
  EXPECT_EQ(painted.baseColorTextureIndex,
            static_cast<int>(textures.at("paint")));
  // The same image as the base color, but as data
  EXPECT_EQ(painted.normalTextureIndex,
            static_cast<int>(textures.at("paint_linear")));
  EXPECT_EQ(painted.metallicRoughnessTextureIndex,
            static_cast<int>(textures.at(m_prefix + "outside")));
  const auto& image = resources.textureImageMap().at("paint");
  ASSERT_EQ(image.pixels.size(), 4u);
  EXPECT_EQ(image.pixels[1], 20u);
  EXPECT_FALSE(image.isData);
  EXPECT_TRUE(resources.textureImageMap().at("paint_linear").isData);

  // Transparent materials are opaque, and the emissive texture is left out
  const auto& glass = *resources.getMaterialFromName("glass");
  EXPECT_FLOAT_EQ(glass.alphaCutoff, 0.0f);
  EXPECT_EQ(glass.emission, glm::vec3(0.0f));
  EXPECT_LE(glass.baseColorTextureIndex, 0);  // The file does not exist

  ASSERT_EQ(resources.getInstances().size(), 4u);
  const auto& wall = instance(resources, "left");
  EXPECT_EQ(wall.meshIndex, resources.getMeshIDFromName("wall"));
  EXPECT_EQ(wall.materialIndex, resources.materialMap().at("painted"));
  EXPECT_EQ(wall.hit_group, MaterialType::eGltfPbr);
  // 90 degrees around Z and then the parent: twice the size, moved by 10
  expectNear(wall.transform * glm::vec4(1, 0, 0, 1), {10, 4, 0});
  const auto& second = instance(resources, "left_primitive1");
  EXPECT_EQ(second.meshIndex, resources.getMeshIDFromName("wall_primitive1"));
  EXPECT_EQ(second.materialIndex,
            resources.materialMap().at("model_material2"));
  EXPECT_EQ(second.transform, wall.transform);
  // Mirrored with a matrix
  const auto& roof = instance(resources, "roof");
  EXPECT_LT(glm::determinant(glm::mat3(roof.transform)), 0.0f);
  expectNear(roof.transform * glm::vec4(1, 2, 3, 1), {-1, 2, 8});
  // The shear is left out
  expectNear(instance(resources, "sheared").transform * glm::vec4(1, 0, 0, 1),
             {1, 0, 0});
}

TEST_F(GltfImport, loadsASavedImportAgain)
{
  const auto path = writeModel("saved", gltfWithContents());
  scene::SceneResourcesManager resources;
  resources.init(std::make_shared<NullDeviceAssets>());
  resources.loadModel(path, "", true);
  resources.loadModel(path, "", true);  // The same model twice
  resources.finalizeSceneResources();
  EXPECT_EQ(resources.getInstances().size(), 8u);
  EXPECT_EQ(resources.getMaterials().size(), 6u);
  EXPECT_EQ(resources.textureMap().size(), 3u);

  scene::SceneManager loaded(std::make_shared<NullDeviceAssets>());
  saveAndLoad(resources, loaded);
  const auto& reloaded = loaded.sceneResourceManager();
  EXPECT_EQ(reloaded.meshMap(), resources.meshMap());
  EXPECT_EQ(reloaded.instanceMap(), resources.instanceMap());
  EXPECT_EQ(reloaded.materialMap(), resources.materialMap());
  EXPECT_EQ(reloaded.textureSourcePaths(), resources.textureSourcePaths());
  for (size_t i = 0; i < resources.getInstances().size(); ++i)
  {
    const auto& expected = resources.getInstances()[i];
    const auto& actual = reloaded.getInstances()[i];
    EXPECT_EQ(actual.meshIndex, expected.meshIndex);
    EXPECT_EQ(actual.materialIndex, expected.materialIndex);
    EXPECT_EQ(actual.hit_group, expected.hit_group);
    for (const glm::vec4 point :
         {glm::vec4(0, 0, 0, 1), glm::vec4(1, 2, 3, 1), glm::vec4(3, 1, 2, 1)})
    {
      expectNear(actual.transform * point, expected.transform * point);
    }
  }
  const auto textureName = [](const auto& scene, int index)
  {
    for (const auto& [name, id] : scene.textureMap())
    {
      if (static_cast<int>(id) == index)
        return name;
    }
    return std::string{};
  };
  for (size_t i = 0; i < resources.getMaterials().size(); ++i)
  {
    const auto& expected = resources.getMaterials()[i];
    const auto& actual = reloaded.getMaterials()[i];
    EXPECT_EQ(actual.baseColorFactor, expected.baseColorFactor);
    EXPECT_EQ(actual.emission, expected.emission);
    EXPECT_EQ(actual.metallicFactor, expected.metallicFactor);
    EXPECT_EQ(actual.roughnessFactor, expected.roughnessFactor);
    EXPECT_EQ(actual.alphaCutoff, expected.alphaCutoff);
    EXPECT_EQ(actual.normalScale, expected.normalScale);
    for (const auto index : {&shaderio::Material::baseColorTextureIndex,
                             &shaderio::Material::normalTextureIndex,
                             &shaderio::Material::metallicRoughnessTextureIndex})
    {
      EXPECT_EQ(textureName(reloaded, actual.*index),
                textureName(resources, expected.*index));
    }
  }
  for (const auto& [name, image] : resources.textureImageMap())
  {
    EXPECT_EQ(reloaded.textureImageMap().at(name).pixels, image.pixels);
    EXPECT_EQ(reloaded.textureImageMap().at(name).isData, image.isData);
  }
}

TEST_F(GltfImport, addsNothingElseForSceneFiles)
{
  const auto path = writeModel("listed", gltfWithContents());
  scene::SceneDefinition definition;
  definition.addMesh("model", path);
  scene::SceneManager manager(std::make_shared<NullDeviceAssets>());
  manager.buildSceneFromDefinition(definition, {""});
  const auto& resources = manager.sceneResourceManager();
  EXPECT_EQ(resources.meshMap().size(), 3u);
  EXPECT_TRUE(resources.getInstances().empty());
  EXPECT_TRUE(resources.getMaterials().empty());
  EXPECT_TRUE(resources.textureMap().empty());
}

TEST_F(GltfImport, importsThroughASceneFile)
{
  const auto path = writeModel("imported", gltfWithContents());
  scene::SceneManager opened(std::make_shared<NullDeviceAssets>());
  opened.sceneResourceManager().loadModel(path, "model", true);
  opened.sceneResourceManager().finalizeSceneResources();
  const auto& expected = opened.sceneResourceManager();

  scene::SceneManager loaded(std::make_shared<NullDeviceAssets>());
  loadJson(R"({"assets":{"meshes":{"model":{"path":")" + path +
               R"(","importGltf":true}}}})",
           loaded);
  const auto& resources = loaded.sceneResourceManager();
  EXPECT_EQ(resources.meshMap(), expected.meshMap());
  EXPECT_EQ(resources.materialMap(), expected.materialMap());
  EXPECT_EQ(resources.textureMap(), expected.textureMap());
  EXPECT_EQ(resources.instanceMap(), expected.instanceMap());
  EXPECT_EQ(instance(resources, "left").transform,
            instance(expected, "left").transform);

  // An object without the option is the same as only the path
  scene::SceneManager listed(std::make_shared<NullDeviceAssets>());
  loadJson(R"({"assets":{"meshes":{"model":{"path":")" + path + R"("}}}})",
           listed);
  EXPECT_EQ(listed.sceneResourceManager().meshMap().size(), 3u);
  EXPECT_TRUE(listed.sceneResourceManager().getInstances().empty());
  EXPECT_TRUE(listed.sceneResourceManager().getMaterials().empty());
}

TEST_F(GltfImport, changesOnlyTheGivenValuesOfAnImport)
{
  const auto path = writeModel("changed", gltfWithContents());
  const std::string start = R"({"assets":{"meshes":{"model":{"path":")" + path +
                            R"(","importGltf":true}})";
  scene::SceneManager original(std::make_shared<NullDeviceAssets>());
  loadJson(start + "}}", original);
  const auto& before = original.sceneResourceManager();

  scene::SceneManager changed(std::make_shared<NullDeviceAssets>());
  // The name of the new texture is also that of an imported one
  loadJson(start + R"(,"textures":{"paint":")" +
               (m_directory / (m_prefix + "outside.png")).string() + R"("}},
"instancesComplete":true,
"materials":[{"id":"painted","roughness":0.125,"normalTextureId":""},
{"id":"new","metallic":0,"textureId":"paint"}],
"instances":[{"name":"left","transform":{"translate":[1,2,3]}},
{"name":"roof","materialId":"new","hitGroup":"Diffuse"},
{"name":"added","meshId":"wall","materialId":"new","hitGroup":"Gltf"}]})",
           changed);
  const auto& after = changed.sceneResourceManager();

  const auto& painted = *after.getMaterialFromName("painted");
  const auto& imported = *before.getMaterialFromName("painted");
  EXPECT_FLOAT_EQ(painted.roughnessFactor, 0.125f);
  EXPECT_LE(painted.normalTextureIndex, 0);
  EXPECT_EQ(painted.baseColorFactor, imported.baseColorFactor);
  EXPECT_EQ(painted.emission, imported.emission);
  EXPECT_EQ(painted.metallicFactor, imported.metallicFactor);
  EXPECT_EQ(painted.alphaCutoff, imported.alphaCutoff);
  EXPECT_EQ(painted.baseColorTextureIndex, imported.baseColorTextureIndex);
  EXPECT_EQ(painted.metallicRoughnessTextureIndex,
            imported.metallicRoughnessTextureIndex);

  EXPECT_EQ(after.getMaterials().size(), 4u);
  EXPECT_EQ(after.getMaterialFromName("new")->baseColorTextureIndex,
            static_cast<int>(after.textureMap().at("paint_1")));

  ASSERT_EQ(after.getInstances().size(), 5u);
  const auto& left = instance(after, "left");
  EXPECT_EQ(left.translation, glm::vec3(1, 2, 3));
  EXPECT_EQ(left.scale, instance(before, "left").scale);
  EXPECT_EQ(left.rotation, instance(before, "left").rotation);
  EXPECT_EQ(left.meshIndex, instance(before, "left").meshIndex);
  EXPECT_EQ(left.materialIndex, instance(before, "left").materialIndex);
  EXPECT_EQ(left.hit_group, MaterialType::eGltfPbr);
  const auto& roof = instance(after, "roof");
  EXPECT_EQ(roof.transform, instance(before, "roof").transform);
  EXPECT_EQ(roof.materialIndex, after.materialMap().at("new"));
  EXPECT_EQ(roof.hit_group, MaterialType::eDiffuse);
}

TEST_F(GltfImport, skipsInstancesWithUnknownNames)
{
  const auto path = writeModel("known", gltfWithContents());
  scene::SceneManager loaded(std::make_shared<NullDeviceAssets>());
  loadJson(R"({"assets":{"meshes":{"gone":"missing.gltf","model":")" + path +
               R"("},"textures":{"gone":"missing.png"}},
"materials":[{"id":"plain","textureId":"gone","normalTextureId":"unknown"}],
"instances":[{"name":"no mesh","meshId":"gone","materialId":"plain"},
{"name":"no material","meshId":"wall","materialId":"gone"},
{"name":"kept","meshId":"wall","materialId":"plain"}]})",
           loaded);
  const auto& resources = loaded.sceneResourceManager();
  ASSERT_EQ(resources.getInstances().size(), 1u);
  EXPECT_TRUE(resources.instanceMap().contains("kept"));
  EXPECT_LE(resources.getMaterialFromName("plain")->baseColorTextureIndex, 0);
  EXPECT_LE(resources.getMaterialFromName("plain")->normalTextureIndex, 0);
}

TEST_F(GltfImport, savesAnImportedSceneWithoutDuplicates)
{
  const auto path = writeModel("twice", gltfWithContents());
  const auto mesh = [&path](const std::string& name)
  { return '"' + name + R"(":{"path":")" + path + R"(","importGltf":true})"; };
  const std::string scene =
      R"({"assets":{"meshes":{)" + mesh("first") + "," + mesh("second") + R"(}},
"materials":[{"id":"painted_1","roughness":0.125}]})";
  scene::SceneManager loaded(std::make_shared<NullDeviceAssets>());
  const auto source = loadJson(scene, loaded);
  const auto& resources = loaded.sceneResourceManager();
  ASSERT_EQ(resources.getInstances().size(), 8u);
  ASSERT_EQ(resources.getMaterials().size(), 6u);
  EXPECT_FLOAT_EQ(resources.getMaterialFromName("painted")->roughnessFactor,
                  0.5f);
  EXPECT_FLOAT_EQ(resources.getMaterialFromName("painted_1")->roughnessFactor,
                  0.125f);

  const auto file = (m_directory / "saved.json").string();
  ASSERT_TRUE(
      scene::SceneSaver::save(file, source, resources, *loaded.camera()));
  scene::SceneDefinition saved;
  ASSERT_TRUE(scene::SceneLoader::load(file, saved));
  ASSERT_EQ(saved.meshPaths.size(), 2u);
  EXPECT_FALSE(saved.meshPaths[0].importGltf);
  scene::SceneManager again(std::make_shared<NullDeviceAssets>());
  again.buildSceneFromDefinition(saved, {""});
  const auto& reloaded = again.sceneResourceManager();
  EXPECT_EQ(reloaded.meshMap(), resources.meshMap());
  EXPECT_EQ(reloaded.materialMap(), resources.materialMap());
  EXPECT_EQ(reloaded.instanceMap(), resources.instanceMap());
  EXPECT_EQ(reloaded.textureSourcePaths(), resources.textureSourcePaths());
  EXPECT_FLOAT_EQ(reloaded.getMaterialFromName("painted_1")->roughnessFactor,
                  0.125f);
}

TEST(EmbeddedImage, findsTheModelAndTheIndexInAPath)
{
  const auto image = scene::EmbeddedImage::fromPath("a#image/b.glb#image12");
  ASSERT_TRUE(image.has_value());
  EXPECT_EQ(image->modelFile, "a#image/b.glb");
  EXPECT_EQ(image->index, 12u);
  EXPECT_EQ(image->path(), "a#image/b.glb#image12");
  EXPECT_FALSE(scene::EmbeddedImage::fromPath("wood.png").has_value());
  EXPECT_FALSE(scene::EmbeddedImage::fromPath("wood#image1.png").has_value());
  EXPECT_FALSE(scene::EmbeddedImage::fromPath("wood#image").has_value());
}
