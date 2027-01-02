#include "lightmap_fingerprint.hpp"

#include <algorithm>
#include <bit>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "core/hash.hpp"
#include "resources/scene_resources.hpp"

namespace scene
{
namespace
{
class Fingerprint
{
public:
  /**********************************************************/
  void bytes(const void* data, size_t size)
  /**********************************************************/
  {
    m_hash.add(data, size);
  }
  /**********************************************************/
  template <typename T> void scalar(T value)
  /**********************************************************/
  {
    static_assert(std::is_integral_v<T> || std::is_enum_v<T>);
    const uint64_t bits = static_cast<uint64_t>(value);
    bytes(&bits, sizeof(bits));
  }
  /**********************************************************/
  void real(float value)
  /**********************************************************/
  { scalar(std::bit_cast<uint32_t>(value)); }
  /**********************************************************/
  void vec(const glm::vec3& v)
  /**********************************************************/
  {
    real(v.x);
    real(v.y);
    real(v.z);
  }
  /**********************************************************/
  void vec(const glm::vec4& v)
  /**********************************************************/
  {
    real(v.x);
    real(v.y);
    real(v.z);
    real(v.w);
  }
  /**********************************************************/
  void text(const std::string& value)
  /**********************************************************/
  {
    scalar(uint64_t(value.size()));
    bytes(value.data(), value.size());
  }
  /**********************************************************/
  void image(const core::Image& value)
  /**********************************************************/
  {
    scalar(value.width);
    scalar(value.height);
    scalar(value.components);
    scalar(value.format);
    scalar(uint64_t(value.pixels.size()));
    bytes(value.pixels.data(), value.pixels.size());
  }
  /**********************************************************/
  std::string finish() const
  /**********************************************************/
  {
    std::ostringstream s;
    s << std::hex << std::setfill('0') << std::setw(16) << m_hash.low()
      << std::setw(16) << m_hash.high();
    return s.str();
  }

private:
  core::ContentHash m_hash;
};

/**********************************************************/
void view(Fingerprint& f, const shaderio::BufferView& v)
/**********************************************************/
{
  f.scalar(v.offset);
  f.scalar(v.count);
  f.scalar(v.byteStride);
}

/**********************************************************/
template <typename Map> void names(Fingerprint& f, const Map& map)
/**********************************************************/
{
  std::vector<std::pair<std::string, uint32_t>> entries(map.begin(), map.end());
  std::sort(entries.begin(), entries.end());
  f.scalar(uint64_t(entries.size()));
  for (const auto& [name, id] : entries)
  {
    f.text(name);
    f.scalar(id);
  }
}

/**********************************************************/
void sourceMeshes(Fingerprint& f, const SceneResourcesManager& resources)
/**********************************************************/
{
  const auto& scene = resources.data();
  // All meshes of a model share one buffer, so hash each buffer only once
  std::unordered_map<uint32_t, uint32_t> buffers;
  f.scalar(uint64_t(scene.meshes.size()));
  for (uint32_t i = 0; i < scene.meshes.size(); ++i)
  {
    const auto& mesh = resources.lightmapSourceMesh(i);
    if (mesh.rawBufferIndex >= scene.meshData.size())
      throw std::runtime_error("Lightmap fingerprint: missing mesh data");
    f.scalar(mesh.indexType);
    view(f, mesh.triMesh.indices);
    view(f, mesh.triMesh.positions);
    view(f, mesh.triMesh.normals);
    view(f, mesh.triMesh.texCoords);
    view(f, mesh.triMesh.tangents);
    view(f, mesh.triMesh.colorVert);
    const auto [buffer, isNew] =
        buffers.try_emplace(mesh.rawBufferIndex, uint32_t(buffers.size()));
    f.scalar(buffer->second);
    if (isNew)
    {
      const auto& data = scene.meshData[mesh.rawBufferIndex];
      f.scalar(uint64_t(data.size()));
      f.bytes(data.data(), data.size());
    }
  }
}
}  // namespace

/**********************************************************/
std::string lightmapUvFingerprint(const SceneResourcesManager& resources)
/**********************************************************/
{
  Fingerprint f;
  f.text("PolyWater lightmap UVs v2");
  sourceMeshes(f, resources);
  const auto& instances = resources.data().instances;
  f.scalar(uint64_t(instances.size()));
  for (const auto& instance : instances)
  {
    f.scalar(instance.meshIndex);
    f.scalar(instance.hit_group);
  }
  return f.finish();
}

/**********************************************************/
std::string lightmapFingerprint(const SceneResourcesManager& resources)
/**********************************************************/
{
  Fingerprint f;
  f.text("PolyWater lightmap scene v2");
  const auto& scene = resources.data();
  names(f, resources.meshMap());
  names(f, resources.instanceMap());
  names(f, resources.materialMap());
  names(f, resources.textureMap());
  sourceMeshes(f, resources);
  f.scalar(uint64_t(scene.instances.size()));
  for (const auto& i : scene.instances)
  {
    f.scalar(i.meshIndex);
    f.scalar(i.materialIndex);
    f.scalar(i.hit_group);
    for (int col = 0; col < 4; ++col)
      f.vec(i.transform[col]);
  }
  f.scalar(uint64_t(scene.materials.size()));
  for (const auto& m : scene.materials)
  {
    f.vec(m.baseColorFactor);
    f.vec(m.ior);
    f.vec(m.asymmetry);
    f.vec(m.emission);
    f.real(m.metallicFactor);
    f.real(m.roughnessFactor);
    f.vec(m.sigma_t);
    f.scalar(m.baseColorTextureIndex);
    // Only when used, so that older bakes stay valid
    if (m.checkerScale > 0.0f)
    {
      f.vec(m.checkerColor);
      f.real(m.checkerScale);
    }
    if (m.alphaCutoff > 0.0f)
    {
      f.real(m.alphaCutoff);
    }
    if (m.normalTextureIndex > 0)
    {
      f.text("normal");
      f.scalar(m.normalTextureIndex);
      f.real(m.normalScale);
    }
    if (m.metallicRoughnessTextureIndex > 0)
    {
      f.text("metallicRoughness");
      f.scalar(m.metallicRoughnessTextureIndex);
    }
  }
  std::vector<std::string> textureNames;
  for (const auto& [name, image] : resources.textureImageMap())
  {
    // Removed textures are still in memory, but not in a saved scene
    const auto isImage = [&image](const auto& item)
    { return static_cast<int64_t>(item.second) == image.textureId; };
    if (std::ranges::any_of(resources.textureMap(), isImage))
      textureNames.push_back(name);
  }
  std::sort(textureNames.begin(), textureNames.end());
  f.scalar(uint64_t(textureNames.size()));
  for (const auto& name : textureNames)
  {
    f.text(name);
    f.image(resources.textureImageMap().at(name));
  }
  const auto& info = scene.sceneInfo;
  f.scalar(info.light.useSky);
  f.scalar(info.light.useEnv);
  f.vec(info.light.backgroundColor);
  if (scene.punctualLights.size() > MAX_LIGHTS)
    throw std::runtime_error("Lightmap fingerprint: invalid light count");
  f.scalar(static_cast<int>(scene.punctualLights.size()));
  for (const auto& l : scene.punctualLights)
  {
    f.vec(l.position);
    f.real(l.intensity);
    f.vec(l.direction);
    f.scalar(l.type);
    f.vec(l.color);
    f.real(l.coneAngle);
  }
  const auto& sky = info.light.skySimpleParam;
  f.vec(sky.sunDirection);
  f.real(sky.angularSizeOfLight);
  f.vec(sky.sunColor);
  f.real(sky.glowSize);
  f.vec(sky.skyColor);
  f.real(sky.glowIntensity);
  f.vec(sky.horizonColor);
  f.real(sky.horizonSize);
  f.vec(sky.groundColor);
  f.real(sky.glowSharpness);
  f.vec(sky.directionUp);
  f.real(sky.sunIntensity);
  f.vec(sky.lightRadiance);
  f.real(sky.brightness);
  if (info.light.useEnv)
  {
    f.real(info.light.envmapLight.rotationAzimuthDegree);
    f.real(info.light.envmapLight.scale);
    f.image(resources.getEnvmap());
  }
  return f.finish();
}
}  // namespace scene
