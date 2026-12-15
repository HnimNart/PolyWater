#include "lightmap_cache.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <random>
#include <set>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "shaders/shared/structs.h"

namespace scene
{
namespace
{
using Json = nlohmann::json;
constexpr uint64_t maxCacheBytes = 512ULL * 1024 * 1024;
constexpr char magic[] = "PWLMC01";
constexpr char uvMagic[] = "PWUVC01";

/**********************************************************/
uint64_t checksum(const std::vector<uint8_t>& bytes)
/**********************************************************/
{
  uint64_t h = 14695981039346656037ULL;
  for (uint8_t b : bytes)
    h = (h ^ b) * 1099511628211ULL;
  return h;
}

/**********************************************************/
void put32(std::vector<uint8_t>& bytes, uint32_t value)
/**********************************************************/
{
  for (int i = 0; i < 4; ++i)
    bytes.push_back(uint8_t(value >> (i * 8)));
}

/**********************************************************/
uint32_t get32(const std::vector<uint8_t>& bytes, size_t offset)
/**********************************************************/
{
  if (offset > bytes.size() || bytes.size() - offset < 4)
    throw std::runtime_error("Truncated lightmap cache");
  uint32_t value = 0;
  for (int i = 0; i < 4; ++i)
    value |= uint32_t(bytes[offset + i]) << (i * 8);
  return value;
}

/**********************************************************/
void validateMeshes(const std::vector<CachedLightmapMesh>& cachedMeshes)
/**********************************************************/
{
  std::set<std::string> meshes;
  if (cachedMeshes.empty())
    throw std::runtime_error("Invalid lightmap cache metadata");
  for (const auto& m : cachedMeshes)
  {
    if (m.name.empty() || !meshes.insert(m.name).second || m.uv.width == 0 ||
        m.uv.height == 0 || m.uv.width > 8192 || m.uv.height > 8192 ||
        m.uv.vertices.empty() || m.uv.indices.empty() ||
        m.uv.indices.size() % 3 != 0)
      throw std::runtime_error("Invalid cached lightmap mesh");
    for (const auto& v : m.uv.vertices)
      if (!std::isfinite(v.uv.x) || !std::isfinite(v.uv.y) ||
          v.uv.x < 0 || v.uv.x > 1 || v.uv.y < 0 || v.uv.y > 1)
        throw std::runtime_error("Invalid cached lightmap UV");
    for (size_t i = 0; i < m.uv.indices.size(); i += 3)
    {
      auto a = m.uv.indices[i], b = m.uv.indices[i + 1], d = m.uv.indices[i + 2];
      if (a >= m.uv.vertices.size() || b >= m.uv.vertices.size() ||
          d >= m.uv.vertices.size() ||
          m.uv.vertices[a].chart != m.uv.vertices[b].chart ||
          m.uv.vertices[a].chart != m.uv.vertices[d].chart)
        throw std::runtime_error("Invalid cached lightmap triangle");
    }
  }
}

/**********************************************************/
void validate(const LightmapUvCache& c)
/**********************************************************/
{
  if (std::endian::native != std::endian::little ||
      c.fingerprint.size() != 32 || c.resolution < 16 ||
      c.resolution > 8192 || c.padding > 32)
    throw std::runtime_error("Invalid lightmap UV cache metadata");
  validateMeshes(c.meshes);
}

/**********************************************************/
void validate(const LightmapCache& c)
/**********************************************************/
{
  if (std::endian::native != std::endian::little ||
      c.fingerprint.size() != 32 || c.resolution < 16 || c.resolution > 8192 ||
      c.samples == 0 || c.samples > 65536 || c.bounces == 0 ||
      c.bounces > 64 || !std::isfinite(c.maxIrradiance) ||
      c.maxIrradiance < 0.0f || c.maxIrradiance > 100.0f || c.padding > 32 ||
      c.instances.empty() || c.instances.size() >= MAX_SCENE_TEXTURES)
    throw std::runtime_error("Invalid lightmap cache metadata");
  validateMeshes(c.meshes);
  std::set<std::string> meshes, instances;
  for (const auto& m : c.meshes)
    meshes.insert(m.name);
  for (const auto& i : c.instances)
  {
    if (i.name.empty() || !instances.insert(i.name).second ||
        !meshes.contains(i.meshName) || i.image.width == 0 ||
        i.image.height == 0 || i.image.width > 8192 || i.image.height > 8192 ||
        i.image.format != core::ImageFormat::RGBA32_SFLOAT ||
        i.image.pixels.size() != size_t(i.image.width) * i.image.height * 16)
      throw std::runtime_error("Invalid cached lightmap image");
    auto it = std::find_if(c.meshes.begin(), c.meshes.end(),
                           [&](const auto& m) { return m.name == i.meshName; });
    if (it->uv.width != i.image.width || it->uv.height != i.image.height)
      throw std::runtime_error("Cached lightmap dimensions do not match mesh");
    for (size_t p = 0; p < i.image.pixels.size(); p += 16)
    {
      float rgba[4];
      std::memcpy(rgba, i.image.pixels.data() + p, sizeof(rgba));
      if (!std::isfinite(rgba[0]) || !std::isfinite(rgba[1]) ||
          !std::isfinite(rgba[2]) || !std::isfinite(rgba[3]) ||
          rgba[0] < 0 || rgba[1] < 0 || rgba[2] < 0)
        throw std::runtime_error("Invalid cached lightmap irradiance");
    }
  }
}

/**********************************************************/
Json encodeMeshes(const std::vector<CachedLightmapMesh>& meshes)
/**********************************************************/
{
  Json result = Json::array();
  for (const auto& m : meshes)
  {
    std::vector<uint8_t> vertices, indices;
    vertices.reserve(m.uv.vertices.size() * 16);
    indices.reserve(m.uv.indices.size() * 4);
    for (const auto& v : m.uv.vertices)
    {
      put32(vertices, std::bit_cast<uint32_t>(v.uv.x));
      put32(vertices, std::bit_cast<uint32_t>(v.uv.y));
      put32(vertices, v.sourceVertex);
      put32(vertices, v.chart);
    }
    for (auto index : m.uv.indices)
      put32(indices, index);
    result.push_back({{"name", m.name}, {"width", m.uv.width},
                      {"height", m.uv.height},
                      {"vertices", Json::binary(std::move(vertices))},
                      {"indices", Json::binary(std::move(indices))}});
  }
  return result;
}

/**********************************************************/
std::vector<CachedLightmapMesh> decodeMeshes(const Json& items)
/**********************************************************/
{
  if (!items.is_array())
    throw std::runtime_error("Invalid cached lightmap mesh list");
  std::vector<CachedLightmapMesh> meshes;
  for (const auto& item : items)
  {
    CachedLightmapMesh m;
    m.name = item.at("name").get<std::string>();
    m.uv.width = item.at("width").get<uint32_t>();
    m.uv.height = item.at("height").get<uint32_t>();
    const auto& verts = item.at("vertices").get_binary();
    const auto& indices = item.at("indices").get_binary();
    if (verts.size() % 16 || indices.size() % 4)
      throw std::runtime_error("Invalid cached mesh data length");
    for (size_t p = 0; p < verts.size(); p += 16)
      m.uv.vertices.push_back({{std::bit_cast<float>(get32(verts, p)),
                                std::bit_cast<float>(get32(verts, p + 4))},
                               get32(verts, p + 8), get32(verts, p + 12)});
    for (size_t p = 0; p < indices.size(); p += 4)
      m.uv.indices.push_back(get32(indices, p));
    meshes.push_back(std::move(m));
  }
  return meshes;
}

/**********************************************************/
void writeCache(const std::filesystem::path& path, const Json& root,
                const char* cacheMagic)
/**********************************************************/
{
  const auto bytes = Json::to_cbor(root);
  if (bytes.size() > maxCacheBytes)
    throw std::runtime_error("Lightmap cache exceeds size limit");
  std::filesystem::create_directories(path.parent_path());
  auto tmp = path;
  tmp += ".tmp-" + std::to_string(std::random_device{}());
  if (std::filesystem::exists(tmp))
    throw std::runtime_error("Lightmap cache temporary file already exists");
  try
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out)
      throw std::runtime_error("Cannot create lightmap cache");
    out.write(cacheMagic, 8);
    const uint64_t hash = checksum(bytes);
    for (int i = 0; i < 8; ++i)
      out.put(char(hash >> (i * 8)));
    out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    out.close();
    if (!out)
      throw std::runtime_error("Cannot write lightmap cache");
#ifdef _WIN32
    if (!MoveFileExW(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
      throw std::runtime_error("Cannot replace lightmap cache");
#else
    std::filesystem::rename(tmp, path);
#endif
  }
  catch (...)
  {
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    throw;
  }
}

/**********************************************************/
std::optional<Json> readCache(const std::filesystem::path& path,
                              const char* cacheMagic)
/**********************************************************/
{
  if (!std::filesystem::exists(path))
    return std::nullopt;
  const auto size = std::filesystem::file_size(path);
  if (size < 16 || size > maxCacheBytes + 16)
    throw std::runtime_error("Invalid lightmap cache size");
  std::ifstream in(path, std::ios::binary);
  std::vector<uint8_t> file(size);
  if (!in.read(reinterpret_cast<char*>(file.data()), size))
    throw std::runtime_error("Cannot read lightmap cache");
  if (std::memcmp(file.data(), cacheMagic, 8) != 0)
    throw std::runtime_error("Unsupported lightmap cache format");
  uint64_t expected = 0;
  for (int i = 0; i < 8; ++i)
    expected |= uint64_t(file[8 + i]) << (i * 8);
  std::vector<uint8_t> bytes(file.begin() + 16, file.end());
  if (checksum(bytes) != expected)
    throw std::runtime_error("Lightmap cache checksum mismatch");
  return Json::from_cbor(bytes);
}
}  // namespace

/**********************************************************/
void saveLightmapCache(const std::filesystem::path& path, const LightmapCache& c)
/**********************************************************/
{
  validate(c);
  Json root = {{"version", 1}, {"fingerprint", c.fingerprint},
               {"resolution", c.resolution}, {"samples", c.samples},
               {"bounces", c.bounces},
               {"maxIrradiance", c.maxIrradiance}, {"padding", c.padding},
               {"meshes", encodeMeshes(c.meshes)}, {"instances", Json::array()}};
  if (c.misEnabled)
    root["misEnabled"] = *c.misEnabled;
  for (const auto& i : c.instances)
    root["instances"].push_back(
        {{"name", i.name}, {"mesh", i.meshName}, {"width", i.image.width},
         {"height", i.image.height}, {"pixels", Json::binary(i.image.pixels)}});
  writeCache(path, root, magic);
}

/**********************************************************/
std::optional<LightmapCache> loadLightmapCache(
    const std::filesystem::path& path, const std::string& fingerprint)
/**********************************************************/
{
  try
  {
    auto content = readCache(path, magic);
    if (!content)
      return std::nullopt;
    const auto& root = *content;
    if (root.at("version").get<uint32_t>() != 1)
      throw std::runtime_error("Unsupported lightmap cache version");
    LightmapCache c;
    c.fingerprint = root.at("fingerprint").get<std::string>();
    if (c.fingerprint != fingerprint)
      return std::nullopt;
    c.resolution = root.at("resolution").get<uint32_t>();
    c.samples = root.at("samples").get<uint32_t>();
    c.bounces = root.at("bounces").get<uint32_t>();
    c.maxIrradiance = root.value("maxIrradiance", 10.0f);
    if (root.contains("misEnabled"))
      c.misEnabled = root.at("misEnabled").get<bool>();
    c.padding = root.at("padding").get<uint32_t>();
    c.meshes = decodeMeshes(root.at("meshes"));
    for (const auto& item : root.at("instances"))
    {
      CachedLightmapInstance i;
      i.name = item.at("name").get<std::string>();
      i.meshName = item.at("mesh").get<std::string>();
      i.image.width = item.at("width").get<uint32_t>();
      i.image.height = item.at("height").get<uint32_t>();
      i.image.format = core::ImageFormat::RGBA32_SFLOAT;
      i.image.pixels = item.at("pixels").get_binary();
      c.instances.push_back(std::move(i));
    }
    validate(c);
    return c;
  }
  catch (const Json::exception& e)
  {
    throw std::runtime_error(std::string("Invalid lightmap cache: ") + e.what());
  }
}

/**********************************************************/
void saveLightmapUvCache(const std::filesystem::path& path,
                         const LightmapUvCache& c)
/**********************************************************/
{
  validate(c);
  Json root = {{"version", 1}, {"fingerprint", c.fingerprint},
               {"resolution", c.resolution}, {"padding", c.padding},
               {"meshes", encodeMeshes(c.meshes)}};
  writeCache(path, root, uvMagic);
}

/**********************************************************/
std::optional<LightmapUvCache> loadLightmapUvCache(
    const std::filesystem::path& path, const std::string& fingerprint)
/**********************************************************/
{
  try
  {
    auto content = readCache(path, uvMagic);
    if (!content)
      return std::nullopt;
    const auto& root = *content;
    if (root.at("version").get<uint32_t>() != 1)
      throw std::runtime_error("Unsupported lightmap UV cache version");
    LightmapUvCache c;
    c.fingerprint = root.at("fingerprint").get<std::string>();
    if (c.fingerprint != fingerprint)
      return std::nullopt;
    c.resolution = root.at("resolution").get<uint32_t>();
    c.padding = root.at("padding").get<uint32_t>();
    c.meshes = decodeMeshes(root.at("meshes"));
    validate(c);
    return c;
  }
  catch (const Json::exception& e)
  {
    throw std::runtime_error(std::string("Invalid lightmap UV cache: ") + e.what());
  }
}
}  // namespace scene
