#include "lightmap_cache.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <type_traits>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "core/hash.hpp"
#include "shaders/shared/structs.h"

namespace scene
{
namespace
{
using Json = nlohmann::json;
constexpr uint64_t maxCacheBytes = 512ULL * 1024 * 1024;
constexpr size_t fingerprintSize = 32;

// File layout: header, JSON metadata as CBOR, then the raw arrays (blob).
// The fingerprint comes first, so that a stale file is not read any further.
struct CacheHeader
{
  char magic[8];
  char fingerprint[fingerprintSize];
  uint64_t checksum;  // Of everything after the header
  uint64_t metadataSize;
};
static_assert(sizeof(CacheHeader) == 56);

// The last two digits are the version. Older versions count as stale.
constexpr char lightmapMagic[] = "PWLMC02";
constexpr char uvMagic[] = "PWUVC02";
constexpr size_t magicTypeSize = 5;

struct CacheContent
{
  Json metadata;
  std::vector<uint8_t> blob;
};

/**********************************************************/
uint64_t checksum(const std::vector<uint8_t>& bytes)
/**********************************************************/
{
  core::ContentHash hash;
  hash.add(bytes.data(), bytes.size());
  return hash.low();
}

/**********************************************************/
template <typename T>
Json appendArray(std::vector<uint8_t>& blob, const std::vector<T>& values)
/**********************************************************/
{
  static_assert(std::is_trivially_copyable_v<T>);
  const auto* begin = reinterpret_cast<const uint8_t*>(values.data());
  Json view = {{"offset", blob.size()}, {"count", values.size()}};
  blob.insert(blob.end(), begin, begin + values.size() * sizeof(T));
  return view;
}

/**********************************************************/
template <typename T>
std::vector<T> readArray(const std::vector<uint8_t>& blob, const Json& view)
/**********************************************************/
{
  static_assert(std::is_trivially_copyable_v<T>);
  const auto offset = view.at("offset").get<size_t>();
  const auto count = view.at("count").get<size_t>();
  if (offset > blob.size() || count > (blob.size() - offset) / sizeof(T))
    throw std::runtime_error("Truncated lightmap cache");
  std::vector<T> values(count);
  if (count > 0)
    std::memcpy(values.data(), blob.data() + offset, count * sizeof(T));
  return values;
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
      c.fingerprint.size() != fingerprintSize || c.resolution < 16 ||
      c.resolution > 8192 || c.padding > 32)
    throw std::runtime_error("Invalid lightmap UV cache metadata");
  validateMeshes(c.meshes);
}

/**********************************************************/
void validate(const LightmapCache& c)
/**********************************************************/
{
  if (std::endian::native != std::endian::little ||
      c.fingerprint.size() != fingerprintSize || c.resolution < 16 ||
      c.resolution > 8192 || c.samples == 0 || c.samples > 65536 ||
      c.bounces == 0 || c.bounces > 64 || !std::isfinite(c.maxIrradiance) ||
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
Json encodeMeshes(const std::vector<CachedLightmapMesh>& meshes,
                  std::vector<uint8_t>& blob)
/**********************************************************/
{
  static_assert(sizeof(LightmapUvVertex) == 16);
  Json result = Json::array();
  for (const auto& m : meshes)
    result.push_back({{"name", m.name},
                      {"width", m.uv.width},
                      {"height", m.uv.height},
                      {"vertices", appendArray(blob, m.uv.vertices)},
                      {"indices", appendArray(blob, m.uv.indices)}});
  return result;
}

/**********************************************************/
std::vector<CachedLightmapMesh> decodeMeshes(const CacheContent& content)
/**********************************************************/
{
  const Json& items = content.metadata.at("meshes");
  if (!items.is_array())
    throw std::runtime_error("Invalid cached lightmap mesh list");
  std::vector<CachedLightmapMesh> meshes;
  for (const auto& item : items)
  {
    CachedLightmapMesh m;
    m.name = item.at("name").get<std::string>();
    m.uv.width = item.at("width").get<uint32_t>();
    m.uv.height = item.at("height").get<uint32_t>();
    m.uv.vertices =
        readArray<LightmapUvVertex>(content.blob, item.at("vertices"));
    m.uv.indices = readArray<uint32_t>(content.blob, item.at("indices"));
    meshes.push_back(std::move(m));
  }
  return meshes;
}

/**********************************************************/
void writeCache(const std::filesystem::path& path, const char* cacheMagic,
                const std::string& fingerprint, const CacheContent& content)
/**********************************************************/
{
  std::vector<uint8_t> bytes = Json::to_cbor(content.metadata);
  CacheHeader header{};
  std::memcpy(header.magic, cacheMagic, sizeof(header.magic));
  std::memcpy(header.fingerprint, fingerprint.data(), fingerprintSize);
  header.metadataSize = bytes.size();
  bytes.insert(bytes.end(), content.blob.begin(), content.blob.end());
  header.checksum = checksum(bytes);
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
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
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
// Returns nothing if there is no file, or if it is stale
std::optional<CacheContent> readCache(const std::filesystem::path& path,
                                      const char* cacheMagic,
                                      const std::string& fingerprint)
/**********************************************************/
{
  if (!std::filesystem::exists(path))
    return std::nullopt;
  const auto size = std::filesystem::file_size(path);
  std::ifstream in(path, std::ios::binary);
  CacheHeader header;
  if (size < sizeof(header) || size > maxCacheBytes + sizeof(header) ||
      !in.read(reinterpret_cast<char*>(&header), sizeof(header)))
    throw std::runtime_error("Invalid lightmap cache size");
  if (std::memcmp(header.magic, cacheMagic, magicTypeSize) != 0)
    throw std::runtime_error("Unsupported lightmap cache format");
  if (std::memcmp(header.magic, cacheMagic, sizeof(header.magic)) != 0 ||
      fingerprint != std::string_view(header.fingerprint, fingerprintSize))
    return std::nullopt;

  CacheContent content;
  content.blob.resize(size - sizeof(header));
  if (!in.read(reinterpret_cast<char*>(content.blob.data()),
               std::streamsize(content.blob.size())))
    throw std::runtime_error("Cannot read lightmap cache");
  if (header.metadataSize > content.blob.size() ||
      checksum(content.blob) != header.checksum)
    throw std::runtime_error("Lightmap cache checksum mismatch");
  const auto metadataEnd =
      content.blob.begin() + std::ptrdiff_t(header.metadataSize);
  content.metadata = Json::from_cbor(content.blob.begin(), metadataEnd);
  content.blob.erase(content.blob.begin(), metadataEnd);
  return content;
}
}  // namespace

/**********************************************************/
void saveLightmapCache(const std::filesystem::path& path,
                       const LightmapCache& c)
/**********************************************************/
{
  validate(c);
  CacheContent content;
  content.metadata = {{"resolution", c.resolution},
                      {"samples", c.samples},
                      {"bounces", c.bounces},
                      {"maxIrradiance", c.maxIrradiance},
                      {"padding", c.padding},
                      {"meshes", encodeMeshes(c.meshes, content.blob)},
                      {"instances", Json::array()}};
  if (c.misEnabled)
    content.metadata["misEnabled"] = *c.misEnabled;
  for (const auto& i : c.instances)
    content.metadata["instances"].push_back(
        {{"name", i.name},
         {"mesh", i.meshName},
         {"width", i.image.width},
         {"height", i.image.height},
         {"pixels", appendArray(content.blob, i.image.pixels)}});
  writeCache(path, lightmapMagic, c.fingerprint, content);
}

/**********************************************************/
std::optional<LightmapCache>
loadLightmapCache(const std::filesystem::path& path,
                  const std::string& fingerprint)
/**********************************************************/
{
  try
  {
    const auto content = readCache(path, lightmapMagic, fingerprint);
    if (!content)
      return std::nullopt;
    const Json& root = content->metadata;
    LightmapCache c;
    c.fingerprint = fingerprint;
    c.resolution = root.at("resolution").get<uint32_t>();
    c.samples = root.at("samples").get<uint32_t>();
    c.bounces = root.at("bounces").get<uint32_t>();
    c.maxIrradiance = root.at("maxIrradiance").get<float>();
    if (root.contains("misEnabled"))
      c.misEnabled = root.at("misEnabled").get<bool>();
    c.padding = root.at("padding").get<uint32_t>();
    c.meshes = decodeMeshes(*content);
    for (const auto& item : root.at("instances"))
    {
      CachedLightmapInstance i;
      i.name = item.at("name").get<std::string>();
      i.meshName = item.at("mesh").get<std::string>();
      i.image.width = item.at("width").get<uint32_t>();
      i.image.height = item.at("height").get<uint32_t>();
      i.image.format = core::ImageFormat::RGBA32_SFLOAT;
      i.image.pixels = readArray<uint8_t>(content->blob, item.at("pixels"));
      c.instances.push_back(std::move(i));
    }
    validate(c);
    return c;
  }
  catch (const Json::exception& e)
  {
    throw std::runtime_error(std::string("Invalid lightmap cache: ") +
                             e.what());
  }
}

/**********************************************************/
void saveLightmapUvCache(const std::filesystem::path& path,
                         const LightmapUvCache& c)
/**********************************************************/
{
  validate(c);
  CacheContent content;
  content.metadata = {{"resolution", c.resolution},
                      {"padding", c.padding},
                      {"meshes", encodeMeshes(c.meshes, content.blob)}};
  writeCache(path, uvMagic, c.fingerprint, content);
}

/**********************************************************/
std::optional<LightmapUvCache>
loadLightmapUvCache(const std::filesystem::path& path,
                    const std::string& fingerprint)
/**********************************************************/
{
  try
  {
    const auto content = readCache(path, uvMagic, fingerprint);
    if (!content)
      return std::nullopt;
    const Json& root = content->metadata;
    LightmapUvCache c;
    c.fingerprint = fingerprint;
    c.resolution = root.at("resolution").get<uint32_t>();
    c.padding = root.at("padding").get<uint32_t>();
    c.meshes = decodeMeshes(*content);
    validate(c);
    return c;
  }
  catch (const Json::exception& e)
  {
    throw std::runtime_error(std::string("Invalid lightmap UV cache: ") +
                             e.what());
  }
}
}  // namespace scene
