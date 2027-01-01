#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

#include "scene/models/obj_utils.hpp"

namespace
{

struct TemporaryObj
{
  std::filesystem::path folder =
      std::filesystem::temp_directory_path() /
      ("polywater-obj-" + std::to_string(std::random_device{}()));

  /**********************************************************/
  TemporaryObj()
  /**********************************************************/
  {
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "test.mtl") << "newmtl red\nKd 1 0 0\n";
    std::ofstream(path()) << "mtllib test.mtl\nusemtl red\n"
                             "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\n"
                             "f 1//1 2//1 3//1\n";
  }
  ~TemporaryObj() { std::filesystem::remove_all(folder); }

  std::string path() const { return (folder / "test.obj").string(); }
};

}  // namespace

/**********************************************************/
TEST(ObjUtils, LoadedMaterialHasNoUnsetValues)
/**********************************************************/
{
  const TemporaryObj obj;
  const auto result = scene::loadObjPrimitives(obj.path());
  ASSERT_EQ(result.materials.size(), 1u);

  const shaderio::Material& material = result.materials[0].pbrData;
  EXPECT_EQ(material.baseColorFactor, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
  EXPECT_EQ(material.baseColorTextureIndex, -1);
  EXPECT_EQ(material.sigma_t, glm::vec3(0.0f));
  EXPECT_EQ(material.asymmetry, glm::vec3(0.0f));
  EXPECT_EQ(material.checkerScale, 0.0f);
}
