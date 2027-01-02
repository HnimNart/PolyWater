#include "gltf_import.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <string_view>
#include <system_error>
#include <utility>

#include <glm/gtc/quaternion.hpp>

#include "core/logger.hpp"
#include "core/math.hpp"
#include "core/path_utils.hpp"
#include "core/string_utils.hpp"
#include "gltf_utils.hpp"

namespace
{

constexpr std::string_view kEmbeddedImageMark = "#image";

// What a model has that is not supported, with the number of times
class Unsupported
{
public:
  /**********************************************************/
  void add(const std::string& what)
  /**********************************************************/
  {
    ++m_counts[what];
  }

  /**********************************************************/
  void log(const std::filesystem::path& filename) const
  /**********************************************************/
  {
    for (const auto& [what, count] : m_counts)
    {
      LOGW("%s: %s (%zu times)\n", filename.filename().string().c_str(),
           what.c_str(), count);
    }
  }

private:
  std::map<std::string, size_t> m_counts;
};

// The path of the image that a texture shows, or empty
/**********************************************************/
std::string findImage(const tinygltf::Model& model,
                      const std::filesystem::path& filename, int textureIndex,
                      Unsupported& unsupported)
/**********************************************************/
{
  const tinygltf::Texture& texture = model.textures.at(textureIndex);
  if (texture.source < 0)
  {
    unsupported.add("left out textures without a PNG or JPEG image");
    return {};
  }
  if (texture.sampler >= 0)
  {
    const tinygltf::Sampler& sampler = model.samplers.at(texture.sampler);
    if (sampler.wrapS != TINYGLTF_TEXTURE_WRAP_REPEAT ||
        sampler.wrapT != TINYGLTF_TEXTURE_WRAP_REPEAT)
    {
      unsupported.add("textures that do not repeat will repeat");
    }
  }

  const tinygltf::Image& image = model.images.at(texture.source);
  if (image.uri.empty())
  {
    if (image.image.empty() ||
        (image.mimeType != "image/png" && image.mimeType != "image/jpeg"))
    {
      unsupported.add("left out textures without a PNG or JPEG image");
      return {};
    }
    return scene::EmbeddedImage{filename.string(),
                                static_cast<size_t>(texture.source)}
        .path();
  }

  std::string uri;
  tinygltf::URIDecode(image.uri, &uri, nullptr);
  std::string extension = core::getExtension(uri);
  core::toLower(extension);
  if (extension != ".png" && extension != ".jpg" && extension != ".jpeg")
  {
    unsupported.add("left out textures without a PNG or JPEG image");
    return {};
  }
  std::vector<std::filesystem::path> directories = core::getTextureDir();
  directories.insert(directories.begin(), filename.parent_path());
  for (const auto& directory : directories)
  {
    std::error_code ec;
    if (std::filesystem::is_regular_file(directory / uri, ec))
    {
      return (directory / uri).lexically_normal().string();
    }
  }
  unsupported.add("left out textures with a missing file");
  return {};
}

/**********************************************************/
scene::GltfMaterial readMaterial(const tinygltf::Model& model,
                                 const std::filesystem::path& filename,
                                 const tinygltf::Material& material,
                                 Unsupported& unsupported)
/**********************************************************/
{
  const auto texture = [&](int index, int texCoord)
  {
    if (index < 0)
    {
      return std::string{};
    }
    if (texCoord != 0)
    {
      unsupported.add("textures with other UVs will use the first ones");
    }
    return findImage(model, filename, index, unsupported);
  };
  const tinygltf::PbrMetallicRoughness& pbr = material.pbrMetallicRoughness;

  scene::GltfMaterial result;
  result.name = material.name;
  for (int i = 0; i < 4; ++i)
  {
    result.data.baseColorFactor[i] =
        static_cast<float>(pbr.baseColorFactor.at(i));
  }
  // The same limits as for scene files
  result.data.metallicFactor =
      std::max(1e-4f, static_cast<float>(pbr.metallicFactor));
  result.data.roughnessFactor =
      std::max(1e-3f, static_cast<float>(pbr.roughnessFactor));
  result.data.normalScale = static_cast<float>(material.normalTexture.scale);
  result.data.baseColorTextureIndex = -1;
  result.baseColorTexture =
      texture(pbr.baseColorTexture.index, pbr.baseColorTexture.texCoord);
  result.normalTexture =
      texture(material.normalTexture.index, material.normalTexture.texCoord);
  result.metallicRoughnessTexture =
      texture(pbr.metallicRoughnessTexture.index,
              pbr.metallicRoughnessTexture.texCoord);

  if (material.emissiveTexture.index >= 0)
  {
    // The factor alone would make all of the surface glow
    unsupported.add("materials with an emissive texture will not glow");
  }
  else
  {
    for (int i = 0; i < 3; ++i)
    {
      result.data.emission[i] =
          static_cast<float>(material.emissiveFactor.at(i));
    }
  }
  if (material.occlusionTexture.index >= 0)
  {
    unsupported.add("left out occlusion textures");
  }
  if (material.alphaMode == "MASK")
  {
    result.data.alphaCutoff = static_cast<float>(material.alphaCutoff);
  }
  else if (material.alphaMode == "BLEND")
  {
    unsupported.add("transparent materials will be opaque");
  }
  return result;
}

// Returns false if nothing of the mesh would be visible
/**********************************************************/
bool decompose(const glm::mat4& transform, scene::GltfInstance& instance,
               Unsupported& unsupported)
/**********************************************************/
{
  glm::mat3 axes(transform);
  const glm::vec3 scale(glm::length(axes[0]), glm::length(axes[1]),
                        glm::length(axes[2]));
  if (!(std::min({scale.x, scale.y, scale.z}) > 0.0f))
  {
    return false;
  }
  for (int i = 0; i < 3; ++i)
  {
    axes[i] /= scale[i];
  }
  constexpr float kMaxShear = 1e-3f;
  if (std::abs(glm::dot(axes[0], axes[1])) > kMaxShear ||
      std::abs(glm::dot(axes[0], axes[2])) > kMaxShear ||
      std::abs(glm::dot(axes[1], axes[2])) > kMaxShear)
  {
    unsupported.add("meshes with a shear will be placed without it");
    axes[1] -= axes[0] * glm::dot(axes[0], axes[1]);
    if (!(glm::length(axes[1]) > 1e-6f))
    {
      return false;
    }
    axes[1] = glm::normalize(axes[1]);
    const glm::vec3 third = glm::cross(axes[0], axes[1]);
    axes[2] = glm::dot(third, axes[2]) < 0.0f ? -third : third;
  }

  instance.translation = glm::vec3(transform[3]);
  instance.scale = scale;
  if (glm::determinant(axes) < 0.0f)
  {
    // A rotation cannot mirror
    instance.scale.x = -instance.scale.x;
    axes[0] = -axes[0];
  }
  instance.rotation = core::fromQuat(glm::normalize(glm::quat_cast(axes)));
  return true;
}

/**********************************************************/
void addInstances(const tinygltf::Model& model, int nodeIndex,
                  const glm::mat4& parentTransform,
                  std::vector<scene::GltfInstance>& instances,
                  Unsupported& unsupported)
/**********************************************************/
{
  const tinygltf::Node& node = model.nodes.at(nodeIndex);
  const glm::mat4 transform = parentTransform * scene::getNodeTransform(node);
  if (node.mesh >= 0)
  {
    scene::GltfInstance instance;
    instance.meshIndex = static_cast<size_t>(node.mesh);
    instance.name =
        node.name.empty() ? model.meshes.at(node.mesh).name : node.name;
    if (decompose(transform, instance, unsupported))
    {
      instances.push_back(std::move(instance));
    }
    else
    {
      unsupported.add("left out meshes that are scaled to nothing");
    }
  }
  for (const int child : node.children)
  {
    addInstances(model, child, transform, instances, unsupported);
  }
}

}  // namespace

namespace scene
{

/**********************************************************/
std::string EmbeddedImage::path() const
/**********************************************************/
{
  return fmt::format("{}{}{}", modelFile, kEmbeddedImageMark, index);
}

/**********************************************************/
std::optional<EmbeddedImage> EmbeddedImage::fromPath(const std::string& path)
/**********************************************************/
{
  const size_t mark = path.rfind(kEmbeddedImageMark);
  if (mark == std::string::npos)
  {
    return std::nullopt;
  }
  EmbeddedImage image{.modelFile = path.substr(0, mark)};
  const char* end = path.data() + path.size();
  const auto [last, error] = std::from_chars(
      path.data() + mark + kEmbeddedImageMark.size(), end, image.index);
  if (error != std::errc{} || last != end)
  {
    return std::nullopt;
  }
  return image;
}

/**********************************************************/
GltfContents readGltfContents(const tinygltf::Model& model,
                              const std::filesystem::path& filename)
/**********************************************************/
{
  Unsupported unsupported;
  GltfContents contents;
  for (const auto& material : model.materials)
  {
    contents.materials.push_back(
        readMaterial(model, filename, material, unsupported));
  }
  const auto primitives = getTrianglePrimitives(model);
  if (std::ranges::any_of(primitives, [](const GltfPrimitive& primitive)
                          { return primitive.primitive->material < 0; }))
  {
    contents.materials.push_back(
        readMaterial(model, filename, tinygltf::Material{}, unsupported));
  }

  if (!model.scenes.empty())
  {
    const int scene = std::max(model.defaultScene, 0);
    for (const int node : model.scenes.at(scene).nodes)
    {
      addInstances(model, node, glm::mat4(1.0f), contents.instances,
                   unsupported);
    }
  }

  if (!model.skins.empty())
  {
    unsupported.add("skins are ignored");
  }
  if (!model.animations.empty())
  {
    unsupported.add("animations are ignored");
  }
  for (const std::string& extension : model.extensionsUsed)
  {
    unsupported.add("the extension " + extension + " is ignored");
  }
  unsupported.log(filename);
  return contents;
}

}  // namespace scene
