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
  TextureID reserveTextureSlot() override { return 0; }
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
    punctual().numLights = 2;
    punctual().lights[0] = makeLight(10.0f);
    punctual().lights[1] = makeLight(20.0f);
    m_instances = scene::trackInstances(m_history, m_scene);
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

  shaderio::PunctualLights& punctual()
  {
    return m_scene.sceneInfo().light.punctual;
  }

  /**********************************************************/
  void endInstanceEdit()
  /**********************************************************/
  {
    m_scene.onInstanceChange();
    m_history.update(0);
  }

  scene::SceneResourcesManager m_scene;
  core::EditHistory m_history;
  core::EditHistory::SourceId m_instances{};
  core::EditHistory::SourceId m_lights{};
  int m_countChanges = 0;
};

}  // namespace

// -----------------------------------------------------------------------
// Instances
// -----------------------------------------------------------------------
TEST_F(SceneEdits, restoresAllInstanceValuesAndTheMatrices)
{
  auto& instance = m_scene.getInstances()[1];
  const shaderio::Instance before = instance;
  instance.translation = glm::vec3(1.0f, 2.0f, 3.0f);
  instance.rotation = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
  instance.scale = glm::vec3(2.0f);
  instance.materialIndex = 4;
  instance.meshIndex = 5;
  instance.hit_group = MaterialType::eMirror;
  const glm::mat4 moved = core::composeTransform(
      instance.translation, instance.rotation, instance.scale);
  endInstanceEdit();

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
  auto& instance = m_scene.getInstances()[0];
  instance.translation.x = 1.0f;
  endInstanceEdit();
  instance.lightmapTextureIndex = 7;  // Baked after the edit
  m_history.update(0);

  m_history.undo();
  EXPECT_EQ(instance.translation.x, 0.0f);
  EXPECT_EQ(instance.lightmapTextureIndex, 7u);
  EXPECT_FALSE(m_history.canUndo());
}

TEST_F(SceneEdits, addingAnInstanceKeepsEarlierSteps)
{
  m_scene.getInstances()[0].translation.x = 1.0f;
  endInstanceEdit();
  addInstance();
  endInstanceEdit();

  m_history.undo();
  EXPECT_EQ(m_scene.getInstances().size(), 3u);
  EXPECT_EQ(m_scene.getInstances()[0].translation.x, 0.0f);
  EXPECT_FALSE(m_history.canUndo());
}

// -----------------------------------------------------------------------
// Lights
// -----------------------------------------------------------------------
TEST_F(SceneEdits, restoresARemovedLight)
{
  punctual().lights[0] = punctual().lights[1];
  punctual().numLights = 1;
  m_history.update(0);
  EXPECT_EQ(m_countChanges, 0);

  m_history.undo();
  ASSERT_EQ(punctual().numLights, 2);
  EXPECT_EQ(punctual().lights[0].intensity, 10.0f);
  EXPECT_EQ(punctual().lights[1].intensity, 20.0f);
  EXPECT_EQ(m_countChanges, 1);

  m_history.redo();
  ASSERT_EQ(punctual().numLights, 1);
  EXPECT_EQ(punctual().lights[0].intensity, 20.0f);
  EXPECT_EQ(m_countChanges, 2);
}

TEST_F(SceneEdits, editingALightDoesNotReportANewCount)
{
  punctual().lights[1].intensity = 5.0f;
  punctual().totalPower = 99.0f;  // Computed, so not a step on its own
  m_history.update(0);
  m_history.undo();
  EXPECT_EQ(punctual().lights[1].intensity, 20.0f);
  EXPECT_EQ(m_countChanges, 0);
}

// -----------------------------------------------------------------------
// Loading another scene
// -----------------------------------------------------------------------
TEST_F(SceneEdits, clearForgetsTheOldScene)
{
  m_scene.getInstances()[1].translation.x = 1.0f;
  punctual().lights[0].intensity = 5.0f;
  endInstanceEdit();

  m_scene.clear();
  addInstance();
  m_history.clear(m_instances);
  m_history.clear(m_lights);
  m_history.update(0);
  EXPECT_FALSE(m_history.canUndo());
  m_history.undo();
  EXPECT_EQ(m_scene.getInstances().size(), 1u);
  EXPECT_EQ(punctual().numLights, 0);
}
