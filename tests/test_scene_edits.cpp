#include <gtest/gtest.h>

#include <memory>

#include "core/edit_history.hpp"
#include "core/math.hpp"
#include "scene/scene_edits.hpp"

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

/**********************************************************/
shaderio::PunctualLight makeLight(float intensity)
/**********************************************************/
{
  shaderio::PunctualLight light{};
  light.type = shaderio::LightType::ePoint;
  light.direction = glm::vec3(0.0f, -1.0f, 0.0f);
  light.color = glm::vec3(1.0f);
  light.intensity = intensity;
  return light;
}

class SceneEdits : public ::testing::Test
{
protected:
  /**********************************************************/
  void SetUp() override
  /**********************************************************/
  {
    m_scene.init(std::make_shared<NullDeviceAssets>());
    addInstance();
    addInstance();
    m_scene.setPunctualLights({makeLight(10.0f), makeLight(20.0f)});
    m_instances = scene::trackInstances(m_history, m_scene,
                                        [this] { ++m_instanceCountChanges; });
    scene::trackMaterials(m_history, m_scene);
    scene::trackMeshes(m_history, m_scene);
    scene::trackTextures(m_history, m_scene);
    m_lights = scene::trackPunctualLights(m_history, m_scene,
                                          [this] { ++m_countChanges; });
  }

  /**********************************************************/
  void addInstance()
  /**********************************************************/
  {
    shaderio::Instance instance{};
    instance.hit_group = MaterialType::eDiffuse;
    m_scene.addInstance(std::move(instance));
  }

  const std::vector<shaderio::PunctualLight>& lights()
  {
    return m_scene.getPunctualLights();
  }

  /**********************************************************/
  void moveInstance(InstanceID id, float x)
  /**********************************************************/
  {
    shaderio::Instance instance = m_scene.getInstances()[id];
    instance.translation.x = x;
    m_scene.setInstance(id, instance);
    m_history.update(0);
  }

  /**********************************************************/
  void setIntensity(size_t index, float intensity)
  /**********************************************************/
  {
    shaderio::PunctualLight light = lights()[index];
    light.intensity = intensity;
    m_scene.setPunctualLight(index, light);
    m_history.update(0);
  }

  scene::SceneResourcesManager m_scene;
  core::EditHistory m_history;
  core::EditHistory::SourceId m_instances{};
  core::EditHistory::SourceId m_lights{};
  int m_countChanges = 0;
  int m_instanceCountChanges = 0;
};

}  // namespace

// -----------------------------------------------------------------------
// Instances
// -----------------------------------------------------------------------
TEST_F(SceneEdits, restoresAllInstanceValuesAndTheMatrices)
{
  const auto& instance = m_scene.getInstances()[1];
  const shaderio::Instance before = instance;
  shaderio::Instance edited = before;
  edited.translation = glm::vec3(1.0f, 2.0f, 3.0f);
  edited.rotation = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
  edited.scale = glm::vec3(2.0f);
  edited.materialIndex = 4;
  edited.meshIndex = 5;
  edited.hit_group = MaterialType::eMirror;
  const glm::mat4 moved =
      core::composeTransform(edited.translation, edited.rotation, edited.scale);
  m_scene.setInstance(1, edited);
  m_history.update(0);

  const uint64_t revision = m_scene.contentRevision();
  m_history.undo();
  EXPECT_NE(m_scene.contentRevision(), revision);
  EXPECT_EQ(instance.translation, before.translation);
  EXPECT_EQ(instance.rotation, before.rotation);
  EXPECT_EQ(instance.scale, before.scale);
  EXPECT_EQ(instance.materialIndex, before.materialIndex);
  EXPECT_EQ(instance.meshIndex, before.meshIndex);
  EXPECT_EQ(instance.hit_group, before.hit_group);
  EXPECT_EQ(instance.transform, before.transform);

  m_history.redo();
  EXPECT_EQ(instance.transform, moved);
  EXPECT_EQ(instance.meshIndex, 5u);
}

TEST_F(SceneEdits, leavesTheLightmapOfAnInstanceAlone)
{
  const auto& instance = m_scene.getInstances()[0];
  moveInstance(0, 1.0f);
  shaderio::Instance baked = instance;
  baked.lightmapTextureIndex = 7;  // Baked after the edit
  m_scene.setInstance(0, baked);
  m_history.update(0);

  m_history.undo();
  EXPECT_EQ(instance.translation.x, 0.0f);
  EXPECT_EQ(instance.lightmapTextureIndex, 7u);
  EXPECT_FALSE(m_history.canUndo());
}

TEST_F(SceneEdits, undoesAddingAnInstance)
{
  moveInstance(0, 1.0f);
  m_scene.createInstance(0);
  m_history.update(0);

  m_history.undo();
  EXPECT_EQ(m_scene.getInstances().size(), 2u);
  EXPECT_EQ(m_scene.getInstances()[0].translation.x, 1.0f);
  m_history.undo();
  EXPECT_EQ(m_scene.getInstances()[0].translation.x, 0.0f);
  EXPECT_FALSE(m_history.canUndo());
}

TEST_F(SceneEdits, removingAnInstanceMovesTheNamesAndCanBeUndone)
{
  m_scene.replaceInstances(0, 2, {});
  for (const char* name : {"a", "b", "c"})
  {
    shaderio::Instance instance{};
    instance.translation.x = static_cast<float>(name[0]);
    m_scene.addInstance(std::move(instance), name);
  }
  m_scene.setInstance(0, m_scene.getInstances()[0]);
  m_history.clear(m_instances);

  m_scene.removeInstance(1);
  m_history.update(0);
  ASSERT_EQ(m_scene.getInstances().size(), 2u);
  EXPECT_EQ(m_scene.instanceMap().size(), 2u);
  EXPECT_EQ(m_scene.instanceMap().at("a"), 0u);
  EXPECT_EQ(m_scene.instanceMap().at("c"), 1u);

  m_history.undo();
  ASSERT_EQ(m_scene.getInstances().size(), 3u);
  EXPECT_EQ(m_scene.instanceMap().at("b"), 1u);
  EXPECT_EQ(m_scene.instanceMap().at("c"), 2u);
  EXPECT_EQ(m_scene.getInstances()[1].translation.x, 'b');
  EXPECT_EQ(m_instanceCountChanges, 1);

  m_history.redo();
  EXPECT_EQ(m_scene.getInstances().size(), 2u);
  EXPECT_FALSE(m_scene.instanceMap().contains("b"));
}

TEST_F(SceneEdits, undoesEditsAndRemovalsOfSeveralInstancesAtOnce)
{
  m_scene.replaceInstances(0, 2, {});
  for (const char* name : {"a", "b", "c", "d"})
  {
    m_scene.addInstance({}, name);
  }
  m_scene.setInstance(0, m_scene.getInstances()[0]);
  m_history.clear(m_instances);

  m_scene.editInstances({0, 2, 3}, [](shaderio::Instance& instance)
                        { instance.materialIndex = 5; });
  m_history.update(0);
  EXPECT_EQ(m_scene.getInstances()[1].materialIndex, 0u);
  EXPECT_EQ(m_scene.getInstances()[3].materialIndex, 5u);

  m_scene.removeInstances({0, 2});
  m_history.update(0);
  ASSERT_EQ(m_scene.getInstances().size(), 2u);
  EXPECT_EQ(m_scene.instanceMap().at("b"), 0u);
  EXPECT_EQ(m_scene.instanceMap().at("d"), 1u);

  m_history.undo();
  ASSERT_EQ(m_scene.getInstances().size(), 4u);
  EXPECT_EQ(m_scene.instanceMap().at("a"), 0u);
  EXPECT_EQ(m_scene.instanceMap().at("c"), 2u);
  EXPECT_EQ(m_scene.getInstances()[2].materialIndex, 5u);
  m_history.undo();
  for (const shaderio::Instance& instance : m_scene.getInstances())
  {
    EXPECT_EQ(instance.materialIndex, 0u);
  }
  EXPECT_FALSE(m_history.canUndo());
}

TEST_F(SceneEdits, editsBeforeARemovalStayUndoable)
{
  moveInstance(1, 1.0f);
  m_scene.removeInstance(0);
  m_history.update(0);
  m_scene.removeInstance(0);  // The scene is empty now
  m_history.update(0);
  EXPECT_TRUE(m_scene.getInstances().empty());

  m_history.undo();
  m_history.undo();
  m_history.undo();
  ASSERT_EQ(m_scene.getInstances().size(), 2u);
  EXPECT_EQ(m_scene.getInstances()[1].translation.x, 0.0f);
  EXPECT_FALSE(m_history.canUndo());

  m_history.redo();
  EXPECT_EQ(m_scene.getInstances()[1].translation.x, 1.0f);
  m_history.redo();
  m_history.redo();
  EXPECT_TRUE(m_scene.getInstances().empty());
}

TEST_F(SceneEdits, undoesTheRemovalOfAMeshAndItsInstancesTogether)
{
  // Mesh 0 is used by the two instances of the fixture
  m_scene.setMeshNames({{"first", 0}, {"second", 1}});
  m_history.update(0);
  shaderio::Instance instance = m_scene.getInstances()[1];
  instance.meshIndex = 1;
  m_scene.setInstance(1, instance);
  m_history.update(0);
  EXPECT_EQ(m_scene.countInstances(0), 1u);

  m_scene.removeMesh(0);
  m_history.update(0);
  ASSERT_EQ(m_scene.getInstances().size(), 1u);
  EXPECT_EQ(m_scene.getInstances()[0].meshIndex, 1u);
  EXPECT_FALSE(m_scene.meshMap().contains("first"));

  m_history.undo();
  EXPECT_EQ(m_scene.getInstances().size(), 2u);
  EXPECT_EQ(m_scene.meshMap().at("first"), 0u);
  m_history.redo();
  EXPECT_EQ(m_scene.getInstances().size(), 1u);
  EXPECT_FALSE(m_scene.meshMap().contains("first"));
}

TEST_F(SceneEdits, aRestoredInstanceDropsTheLightmapOfAnOlderBake)
{
  shaderio::Instance instance = m_scene.getInstances()[0];
  instance.lightmapTextureIndex = 7;
  m_scene.setInstance(0, instance);
  m_history.update(0);
  const scene::InstanceEntry entry = m_scene.instanceEntry(0);

  m_scene.replaceInstances(0, 1, {entry});
  EXPECT_EQ(m_scene.getInstances()[0].lightmapTextureIndex, 7u);
  scene::InstanceEntry older = entry;
  --older.lightmapRevision;
  m_scene.replaceInstances(0, 1, {older});
  EXPECT_EQ(m_scene.getInstances()[0].lightmapTextureIndex, 0u);
}

// -----------------------------------------------------------------------
// Materials
// -----------------------------------------------------------------------
TEST_F(SceneEdits, restoresAMaterial)
{
  shaderio::Material material{};
  material.roughnessFactor = 0.25f;
  material.baseColorTextureIndex = -1;
  const MaterialID id = m_scene.createMaterial(std::move(material));
  m_history.update(0);
  EXPECT_FALSE(m_history.canUndo());

  shaderio::Material edited = m_scene.getMaterials()[id];
  edited.roughnessFactor = 0.75f;
  m_scene.setMaterial(id, edited);
  m_history.update(0);

  m_history.undo();
  EXPECT_EQ(m_scene.getMaterials()[id].roughnessFactor, 0.25f);
  m_history.redo();
  EXPECT_EQ(m_scene.getMaterials()[id].roughnessFactor, 0.75f);
}

TEST_F(SceneEdits, keepsColorsAndDataInSeparateTextures)
{
  const TextureID color = m_scene.addTexture("wood", "wood.png");
  const TextureID data = m_scene.addTexture("bumps", "bumps.png", true);
  shaderio::Material material{};
  material.baseColorTextureIndex = static_cast<int>(color);
  material.normalTextureIndex = static_cast<int>(data);
  material.metallicRoughnessTextureIndex = static_cast<int>(color);
  const MaterialID id = m_scene.addMaterial(std::move(material));

  const shaderio::Material& stored = m_scene.getMaterials()[id];
  EXPECT_EQ(stored.baseColorTextureIndex, static_cast<int>(color));
  EXPECT_EQ(stored.normalTextureIndex, static_cast<int>(data));
  const TextureID linear = m_scene.textureMap().at("wood_linear");
  EXPECT_NE(linear, color);
  EXPECT_EQ(stored.metallicRoughnessTextureIndex, static_cast<int>(linear));
  EXPECT_EQ(m_scene.textureSourcePaths().at("wood_linear"), "wood.png");

  // The other material finds the same one
  shaderio::Material other{};
  other.normalTextureIndex = static_cast<int>(color);
  const MaterialID otherId = m_scene.addMaterial(std::move(other));
  EXPECT_EQ(m_scene.getMaterials()[otherId].normalTextureIndex,
            static_cast<int>(linear));
  EXPECT_EQ(m_scene.textureMap().size(), 3u);
  EXPECT_EQ(m_scene.countMaterials(linear), 2u);

  m_scene.removeTexture(linear);
  EXPECT_EQ(m_scene.countMaterials(linear), 0u);
  EXPECT_EQ(m_scene.getMaterials()[otherId].normalTextureIndex, -1);
}

TEST_F(SceneEdits, undoesTheRemovalOfATextureInItsMaterials)
{
  const TextureID texture = m_scene.addTexture("wood", "wood.png");
  shaderio::Material material{};
  material.baseColorTextureIndex = static_cast<int>(texture);
  const MaterialID id = m_scene.createMaterial(std::move(material));
  m_history.update(0);
  EXPECT_EQ(m_scene.countMaterials(texture), 1u);

  m_scene.removeTexture(texture);
  m_history.update(0);
  EXPECT_EQ(m_scene.getMaterials()[id].baseColorTextureIndex, -1);
  EXPECT_TRUE(m_scene.textureMap().empty());

  m_history.undo();
  EXPECT_EQ(m_scene.getMaterials()[id].baseColorTextureIndex,
            static_cast<int>(texture));
  EXPECT_EQ(m_scene.textureMap().at("wood"), texture);

  m_history.redo();
  EXPECT_TRUE(m_scene.textureMap().empty());
  // Adding the file again finds the texture that is still loaded
  EXPECT_EQ(m_scene.addTexture("wood", "wood.png"), texture);
  EXPECT_EQ(m_scene.textureMap().size(), 1u);
}

// -----------------------------------------------------------------------
// Lights
// -----------------------------------------------------------------------
TEST_F(SceneEdits, restoresARemovedLight)
{
  m_scene.removePunctualLight(0);
  m_history.update(0);
  EXPECT_EQ(m_countChanges, 0);

  m_history.undo();
  ASSERT_EQ(lights().size(), 2u);
  EXPECT_EQ(lights()[0].intensity, 10.0f);
  EXPECT_EQ(lights()[1].intensity, 20.0f);
  EXPECT_EQ(m_countChanges, 1);

  m_history.redo();
  ASSERT_EQ(lights().size(), 1u);
  EXPECT_EQ(lights()[0].intensity, 20.0f);
  EXPECT_EQ(m_countChanges, 2);
}

TEST_F(SceneEdits, editingALightDoesNotReportANewCount)
{
  setIntensity(1, 5.0f);
  m_history.undo();
  EXPECT_EQ(lights()[1].intensity, 20.0f);
  EXPECT_EQ(m_countChanges, 0);
}

// -----------------------------------------------------------------------
// Loading another scene
// -----------------------------------------------------------------------
TEST_F(SceneEdits, clearForgetsTheOldScene)
{
  moveInstance(1, 1.0f);
  setIntensity(0, 5.0f);

  m_scene.clear();
  addInstance();
  m_history.clear(m_instances);
  m_history.clear(m_lights);
  m_history.update(0);
  EXPECT_FALSE(m_history.canUndo());
  m_history.undo();
  EXPECT_EQ(m_scene.getInstances().size(), 1u);
  EXPECT_TRUE(lights().empty());
}
