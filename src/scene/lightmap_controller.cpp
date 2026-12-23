#include "lightmap_controller.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "core/logger.hpp"
#include "core/parallel.hpp"
#include "core/timers.hpp"
#include "lightmap/lightmap_cache.hpp"
#include "lightmap/lightmap_mesh.hpp"
#include "lightmap_fingerprint.hpp"

namespace scene
{
namespace
{

/**********************************************************/
template <typename Map> std::string lightmapName(const Map& names, uint32_t id)
/**********************************************************/
{
  std::string result;
  for (const auto& [name, value] : names)
    if (value == id && (result.empty() || name < result))
      result = name;
  if (result.empty())
    throw std::runtime_error("Lightmap resource has no stable name");
  return result;
}

/**********************************************************/
struct LightmapSource
{
  std::vector<shaderio::MeshPrimitive> meshes;
  std::vector<std::vector<uint8_t>> meshData;
};

/**********************************************************/
LightmapSource lightmapSource(const scene::SceneResourcesManager& resources,
                              MeshID meshId)
/**********************************************************/
{
  const auto& original = resources.lightmapSourceMesh(meshId);
  const auto& data = resources.data();
  if (original.rawBufferIndex >= data.meshData.size())
    throw std::runtime_error("Lightmap source mesh buffer is missing");
  LightmapSource source;
  source.meshData.push_back(data.meshData[original.rawBufferIndex]);
  source.meshes.push_back(original);
  source.meshes[0].rawBufferIndex = 0;
  return source;
}

/**********************************************************/
std::filesystem::path lightmapCachePath(const std::filesystem::path& scenePath)
/**********************************************************/
{
  const std::string name =
      std::filesystem::absolute(scenePath).lexically_normal().generic_string();
  uint64_t hash = 14695981039346656037ULL;
  for (unsigned char c : name)
    hash = (hash ^ c) * 1099511628211ULL;
  std::ostringstream filename;
  filename << std::hex << std::setfill('0') << std::setw(16) << hash
           << ".lightmap";
  return std::filesystem::path(ROOT_DIR) / ".cache" / "lightmaps" /
         filename.str();
}

/**********************************************************/
bool sameLightmapUvs(
    const LightmapController::PreparedUvs& previous,
    const std::map<MeshID, LightmapController::PreparedMesh>& meshes)
/**********************************************************/
{
  if (previous.meshes.size() != meshes.size())
    return false;
  for (const auto& [id, mesh] : meshes)
  {
    const auto it = previous.meshes.find(id);
    if (it == previous.meshes.end())
      return false;
    const auto& a = it->second.uv;
    const auto& b = mesh.uv;
    if (a.width != b.width || a.height != b.height || a.indices != b.indices ||
        a.vertices.size() != b.vertices.size())
      return false;
    for (size_t i = 0; i < a.vertices.size(); ++i)
      if (a.vertices[i].uv != b.vertices[i].uv ||
          a.vertices[i].sourceVertex != b.vertices[i].sourceVertex ||
          a.vertices[i].chart != b.vertices[i].chart)
        return false;
  }
  return true;
}

/**********************************************************/
std::map<MeshID, LightmapController::PreparedMesh>
prepareCachedMeshes(const SceneResourcesManager& resources,
                    const std::vector<CachedLightmapMesh>& cachedMeshes)
/**********************************************************/
{
  std::vector<MeshID> ids;
  ids.reserve(cachedMeshes.size());
  for (const auto& mesh : cachedMeshes)
  {
    const auto it = resources.meshMap().find(mesh.name);
    if (it == resources.meshMap().end())
      throw std::runtime_error("Cached lightmap mesh is missing");
    ids.push_back(it->second);
  }

  std::vector<LightmapController::PreparedMesh> prepared(ids.size());
  const auto& meshData = resources.data().meshData;
  core::parallelFor(
      ids.size(),
      [&](size_t i)
      {
        const std::vector source{resources.lightmapSourceMesh(ids[i])};
        const auto& uv = cachedMeshes[i].uv;
        prepared[i] = {readLightmapGeometry(source, meshData, 0), uv,
                       buildLightmapMesh(source, meshData, 0, uv)};
      });

  std::map<MeshID, LightmapController::PreparedMesh> result;
  for (size_t i = 0; i < ids.size(); ++i)
    result.emplace(ids[i], std::move(prepared[i]));
  return result;
}
}  // namespace

/**********************************************************/
LightmapController::LightmapController(SceneResourcesManager& resources,
                                       Backend backend) :
    m_resources(resources), m_backend(std::move(backend))
/**********************************************************/
{
  if (!m_backend.availableTextures || !m_backend.waitForIdle || !m_backend.bake)
    throw std::invalid_argument("Incomplete lightmap backend");
}

/**********************************************************/
LightmapController::~LightmapController()
/**********************************************************/
{
  reset();
}

/**********************************************************/
void LightmapController::reset()
/**********************************************************/
{
  if (m_bakeJob && m_bakeJob->uvProgress)
    m_bakeJob->uvProgress->cancel = true;
  m_bakeJob.reset();
  m_preparedUvs.reset();
  ++m_preparedUvsRevision;
  m_uvPreviewRevision.reset();
  m_uvRequested = false;
  m_bakeRequested = false;
  m_bakedRevision.reset();
  m_bakedMisEnabled.reset();
  m_bakedUvsRevision.reset();
  m_bakeTiming.reset();
  m_bakeStatus.clear();
  m_changed = false;
}

/**********************************************************/
void LightmapController::load(const std::filesystem::path& scenePath)
/**********************************************************/
{
  reset();
  m_lightmapCachePath = lightmapCachePath(scenePath);
  m_lightmapUvCachePath = m_lightmapCachePath;
  m_lightmapUvCachePath.replace_extension(".uvmap");
  restoreLightmapCache();
  restoreLightmapUvs();
}

/**********************************************************/
void LightmapController::requestUvs()
/**********************************************************/
{
  m_uvRequested = true;
}

/**********************************************************/
void LightmapController::requestBake()
/**********************************************************/
{
  m_bakeRequested = true;
}

/**********************************************************/
void LightmapController::cancel()
/**********************************************************/
{
  if (!m_bakeJob)
    return;
  if (m_bakeJob->uvProgress)
    m_bakeJob->uvProgress->cancel = true;
  m_bakeJob->cancelled = true;
  m_bakeStatus = "Cancelling";
}

/**********************************************************/
bool LightmapController::update()
/**********************************************************/
{
  if (m_uvRequested)
  {
    m_uvRequested = false;
    beginUvGeneration();
  }
  else if (m_bakeRequested)
  {
    m_bakeRequested = false;
    beginBake();
  }
  if (m_bakeJob)
    stepLightmapBake();
  return std::exchange(m_changed, false);
}

/**********************************************************/
std::optional<LightmapController::Progress> LightmapController::progress() const
/**********************************************************/
{
  if (!m_bakeJob)
    return std::nullopt;
  const auto& job = *m_bakeJob;
  const float uv =
      (float(job.nextMesh) +
       (job.uvProgress ? float(job.uvProgress->percent.load()) / 100.0f
                       : 0.0f)) /
      float(job.meshIds.size());
  const float row =
      job.currentHeight ? float(job.nextRow) / float(job.currentHeight) : 0.0f;
  return Progress{uv, (float(job.nextInstance) + row) /
                          float(job.receivers.size())};
}

/**********************************************************/
std::optional<LightmapController::BakeTiming>
LightmapController::bakeTiming() const
/**********************************************************/
{
  auto timing = m_bakeTiming;
  if (timing && timing->running)
    timing->elapsedSeconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                      m_bakeStart)
            .count();
  return timing;
}

/**********************************************************/
void LightmapController::finishBakeTiming()
/**********************************************************/
{
  if (m_bakeTiming && m_bakeTiming->running)
  {
    m_bakeTiming = bakeTiming();
    m_bakeTiming->running = false;
  }
}

/**********************************************************/
void LightmapController::beginUvGeneration()
/**********************************************************/
{
  try
  {
    auto job = createBakeJob();
    m_bakeStatus = "Generating lightmap UVs";
    m_bakeJob = std::move(job);
  }
  catch (const std::exception& e)
  {
    m_bakeStatus = std::string("Bake failed: ") + e.what();
    LOGW("%s\n", m_bakeStatus.c_str());
    m_bakeJob.reset();
  }
}

/**********************************************************/
void LightmapController::beginBake()
/**********************************************************/
{
  m_bakeTiming.reset();
  try
  {
    if (!m_preparedUvs)
      throw std::runtime_error(
          "Generate lightmap UVs before baking indirect lighting");

    auto job = createBakeJob();
    if (m_preparedUvs->resolution != job.resolution ||
        m_preparedUvs->fingerprint != job.uvFingerprint)
      throw std::runtime_error(
          "Lightmap UVs are stale; generate UVs before baking");

    job.padding = m_preparedUvs->padding;
    job.meshes = m_preparedUvs->meshes;
    job.nextMesh = job.meshIds.size();
    prepareLightmapBake(job);
    m_bakeStart = std::chrono::steady_clock::now();
    m_bakeTiming = BakeTiming{.running = true};
    m_bakeJob = std::move(job);
  }
  catch (const std::exception& e)
  {
    m_bakeStatus = std::string("Bake failed: ") + e.what();
    LOGW("%s\n", m_bakeStatus.c_str());
    m_bakeJob.reset();
  }
}

/**********************************************************/
LightmapController::BakeJob LightmapController::createBakeJob() const
/**********************************************************/
{
  const auto& sceneData = m_resources.data();
  BakeJob job;
  job.revision = m_resources.contentRevision();
  job.resolution = m_settings.resolution;
  job.uvFingerprint = scene::lightmapUvFingerprint(m_resources);
  for (size_t i = 0; i < sceneData.instances.size(); ++i)
  {
    const auto& instance = sceneData.instances[i];
    if (instance.meshIndex >= sceneData.meshes.size() ||
        instance.materialIndex >= sceneData.materials.size())
      throw std::runtime_error("Scene contains an invalid instance");
    if (m_resources.lightmapSourceMesh(instance.meshIndex)
            .triMesh.normals.count == 0)
      throw std::runtime_error(
          "All meshes in a lightmap bake require vertex normals");
    if (instance.hit_group != MaterialType::eDiffuse &&
        instance.hit_group != MaterialType::eGltfPbr)
      continue;
    job.receivers.push_back(static_cast<InstanceID>(i));
    if (!job.meshes.contains(instance.meshIndex))
    {
      job.meshes.emplace(instance.meshIndex, PreparedMesh{});
      job.meshIds.push_back(instance.meshIndex);
    }
  }
  if (job.receivers.empty())
    throw std::runtime_error("Scene has no diffuse lightmap receivers");
  return job;
}

/**********************************************************/
void LightmapController::saveLightmapUvs(const BakeJob& job)
/**********************************************************/
{
  const auto& resources = m_resources;
  scene::LightmapUvCache cache;
  cache.fingerprint = job.uvFingerprint;
  cache.resolution = uint32_t(job.resolution);
  cache.padding = job.padding;
  for (const auto& [meshId, mesh] : job.meshes)
    cache.meshes.push_back(
        {lightmapName(resources.meshMap(), meshId), mesh.uv});
  scene::saveLightmapUvCache(m_lightmapUvCachePath, cache);
}

/**********************************************************/
void LightmapController::prepareLightmapBake(BakeJob& job)
/**********************************************************/
{
  auto& resources = m_resources;
  if (!std::isfinite(m_settings.maxIrradiance) ||
      m_settings.maxIrradiance < 0.0f || m_settings.maxIrradiance > 100.0f)
    throw std::invalid_argument("Maximum lightmap irradiance must be 0..100");
  if (m_settings.rowsPerStep < 1 || m_settings.rowsPerStep > 8192)
    throw std::invalid_argument("Lightmap rows per step must be 1..8192");
  if (job.receivers.size() > m_backend.availableTextures())
    throw std::runtime_error(
        "Insufficient texture slots for lightmap receivers");
  uint64_t cacheBytes = 0;
  for (const auto& [id, mesh] : job.meshes)
    cacheBytes +=
        mesh.uv.vertices.size() * 16ULL + mesh.uv.indices.size() * 4ULL;
  for (auto id : job.receivers)
  {
    const auto& uv = job.meshes.at(resources.data().instances[id].meshIndex).uv;
    cacheBytes += uint64_t(uv.width) * uv.height * 16ULL;
  }
  if (cacheBytes > 500ULL * 1024 * 1024)
    throw std::runtime_error("Lightmap bake exceeds the cache size limit");
  job.fingerprint = scene::lightmapFingerprint(resources);
  job.samples = m_settings.samples;
  job.bounces = m_settings.bounces;
  job.rowsPerStep = static_cast<uint32_t>(m_settings.rowsPerStep);
  job.maxIrradiance = m_settings.maxIrradiance;
  job.misEnabled = m_settings.misEnabled;
  job.denoise = m_settings.denoise;
  job.denoiseStrength = m_settings.denoiseStrength;
  job.textures.reserve(job.receivers.size());
  m_bakeStatus = "Baking indirect lighting";
}

/**********************************************************/
void LightmapController::stepLightmapBake()
/**********************************************************/
{
  try
  {
    auto& job = *m_bakeJob;
    if (job.cancelled)
    {
      if (job.uvTask.valid() && job.uvTask.wait_for(std::chrono::seconds(0)) !=
                                    std::future_status::ready)
        return;
      finishBakeTiming();
      m_bakeJob.reset();
      m_bakeStatus = "Bake cancelled";
      return;
    }
    if (m_resources.contentRevision() != job.revision)
    {
      if (job.uvProgress)
        job.uvProgress->cancel = true;
      throw std::runtime_error("Scene changed during baking; bake cancelled");
    }
    if (job.nextMesh < job.meshIds.size())
    {
      stepUvGeneration(job);
      return;
    }
    stepCurrentLightmapInstance(job);
  }
  catch (const std::exception& e)
  {
    finishBakeTiming();
    m_bakeStatus = std::string("Bake failed: ") + e.what();
    LOGW("%s\n", m_bakeStatus.c_str());
    m_bakeJob.reset();
  }
}

/**********************************************************/
void LightmapController::stepUvGeneration(BakeJob& job)
/**********************************************************/
{
  if (!job.uvTask.valid())
  {
    startUvGenerationTask(job);
    return;
  }
  if (job.uvTask.wait_for(std::chrono::seconds(0)) !=
      std::future_status::ready)
    return;
  collectUvGenerationTask(job);
  if (job.nextMesh == job.meshIds.size())
    finishUvGeneration(job);
}

/**********************************************************/
void LightmapController::startUvGenerationTask(BakeJob& job)
/**********************************************************/
{
  auto source = lightmapSource(m_resources, job.meshIds[job.nextMesh]);
  job.uvProgress = std::make_shared<BakeJob::UvProgress>();
  auto progress = job.uvProgress;
  const auto resolution = uint32_t(job.resolution);
  const auto padding = job.padding;
  job.uvTask = std::async(
      std::launch::async,
      [source = std::move(source), progress, resolution, padding]()
      {
        PreparedMesh mesh;
        mesh.geometry =
            scene::readLightmapGeometry(source.meshes, source.meshData, 0);
        mesh.uv = scene::generateLightmapUvs(
            mesh.geometry.positions, mesh.geometry.indices, resolution,
            padding,
            [progress](int category, int percent)
            {
              int value = std::clamp(category * 25 + percent / 4, 0, 100);
              int previous = progress->percent.load();
              while (previous < value &&
                     !progress->percent.compare_exchange_weak(previous, value))
              {
              }
              return !progress->cancel.load();
            });
        if (!progress->cancel)
          mesh.payload = scene::buildLightmapMesh(
              source.meshes, source.meshData, 0, mesh.uv);
        return mesh;
      });
}

/**********************************************************/
void LightmapController::collectUvGenerationTask(BakeJob& job)
/**********************************************************/
{
  const MeshID meshId = job.meshIds[job.nextMesh];
  auto preparedMesh = job.uvTask.get();
  if (preparedMesh.uv.skippedDegenerateTriangles)
  {
    std::string name = std::to_string(meshId);
    for (const auto& [meshName, id] : m_resources.meshMap())
      if (id == meshId)
      {
        name = meshName;
        break;
      }
    LOGW("Lightmap mesh '%s' (%u): skipped %zu degenerate triangles "
         "during UV generation\n",
         name.c_str(), meshId, preparedMesh.uv.skippedDegenerateTriangles);
  }
  job.meshes.at(meshId) = std::move(preparedMesh);
  job.uvProgress.reset();
  ++job.nextMesh;
}

/**********************************************************/
void LightmapController::finishUvGeneration(BakeJob& job)
/**********************************************************/
{
  std::string cacheError;
  try
  {
    saveLightmapUvs(job);
    LOGI("Lightmap UVs saved to %s\n", m_lightmapUvCachePath.string().c_str());
  }
  catch (const std::exception& e)
  {
    cacheError = e.what();
    LOGW("Could not save lightmap UVs: %s\n", e.what());
  }
  const bool sameBakedUvs = bakedUvsCurrent() && m_preparedUvs &&
                            sameLightmapUvs(*m_preparedUvs, job.meshes);
  if (!sameBakedUvs)
  {
    std::vector<scene::LightmapMeshUpload> meshes;
    meshes.reserve(job.meshes.size());
    for (const auto& [meshId, mesh] : job.meshes)
      meshes.push_back({meshId, mesh.payload});
    m_backend.waitForIdle();
    m_resources.installLightmapMeshes(std::move(meshes));
    m_resources.installLightmapTextures({});
  }
  m_preparedUvs = PreparedUvs{std::move(job.uvFingerprint), job.resolution,
                              job.padding, std::move(job.meshes)};
  ++m_preparedUvsRevision;
  if (sameBakedUvs)
    m_bakedUvsRevision = m_preparedUvsRevision;
  m_uvPreviewRevision.reset();
  m_bakeJob.reset();
  m_bakeStatus = cacheError.empty()
                     ? "Lightmap UVs saved; bake indirect lighting"
                     : "Lightmap UVs ready, but not saved: " + cacheError;
}

/**********************************************************/
void LightmapController::stepCurrentLightmapInstance(BakeJob& job)
/**********************************************************/
{
  const InstanceID instanceId = job.receivers[job.nextInstance];
  const auto& instance = m_resources.data().instances[instanceId];
  const auto& mesh = job.meshes.at(instance.meshIndex);
  if (job.surface.empty())
    prepareLightmapSurface(job, instanceId, instance, mesh);
  if (!bakeLightmapRows(job, mesh))
    return;
  finishLightmapInstance(job, instanceId, mesh);
  if (job.nextInstance == job.receivers.size())
    finishLightmapBake(job);
}

/**********************************************************/
void LightmapController::prepareLightmapSurface(
    BakeJob& job, InstanceID instanceId, const shaderio::Instance& instance,
    const PreparedMesh& mesh)
/**********************************************************/
{
  try
  {
    auto surface = scene::generateLightmapSurface(
        mesh.uv, mesh.geometry.positions, mesh.geometry.normals,
        instance.transform);
    job.surface = std::move(surface.samples);
    job.skippedUvTriangles += surface.skippedUvTriangles;
    if (surface.skippedUvTriangles)
      LOGW("Lightmap instance %u (mesh %u): skipped %zu degenerate UV "
           "triangles\n",
           instanceId, instance.meshIndex, surface.skippedUvTriangles);
  }
  catch (const std::exception& e)
  {
    std::string name = std::to_string(instanceId);
    for (const auto& [instanceName, id] : m_resources.instanceMap())
      if (id == instanceId)
      {
        name = instanceName;
        break;
      }
    throw std::runtime_error(fmt::format("Instance '{}' (mesh {}): {}", name,
                                         instance.meshIndex, e.what()));
  }
  if (std::none_of(job.surface.begin(), job.surface.end(),
                   [](const auto& sample) { return sample.covered; }))
    throw std::invalid_argument("Lightmap surface has no covered texels");
  job.texels.assign(job.surface.size(), glm::vec4(0.0f));
  job.currentHeight = mesh.uv.height;
}

/**********************************************************/
bool LightmapController::bakeLightmapRows(BakeJob& job,
                                          const PreparedMesh& mesh)
/**********************************************************/
{
  const uint32_t rows = std::min(job.rowsPerStep, mesh.uv.height - job.nextRow);
  const size_t offset = size_t(job.nextRow) * mesh.uv.width;
  const auto surface =
      std::span(job.surface).subspan(offset, size_t(rows) * mesh.uv.width);
  if (std::any_of(surface.begin(), surface.end(),
                  [](const auto& sample) { return sample.covered; }))
  {
    const auto stepStart = std::chrono::steady_clock::now();
    auto texels = m_backend.bake({.sceneInfo = m_resources.sceneInfo(),
                                  .width = mesh.uv.width,
                                  .height = rows,
                                  .surface = surface,
                                  .samples = job.samples,
                                  .bounces = job.bounces,
                                  .padding = 0,
                                  .rowOffset = job.nextRow,
                                  .maxIrradiance = job.maxIrradiance,
                                  .misEnabled = job.misEnabled});
    const double stepSeconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                      stepStart)
            .count();
    m_bakeTiming->lastStepSeconds = stepSeconds;
    m_bakeTiming->backendSeconds += stepSeconds;
    ++m_bakeTiming->steps;
    if (texels.size() != surface.size())
      throw std::runtime_error("Lightmap backend returned an invalid tile size");
    std::copy(texels.begin(), texels.end(), job.texels.begin() + offset);
  }
  job.nextRow += rows;
  return job.nextRow == mesh.uv.height;
}

/**********************************************************/
void LightmapController::finishLightmapInstance(
    BakeJob& job, InstanceID instanceId, const PreparedMesh& mesh)
/**********************************************************/
{
  if (job.denoise)
    scene::denoiseLightmap(mesh.uv.width, mesh.uv.height, job.surface,
                           job.texels, job.denoiseStrength);
  scene::dilateLightmap(mesh.uv.width, mesh.uv.height, job.surface, job.texels,
                        job.padding);
  core::Image image;
  image.width = mesh.uv.width;
  image.height = mesh.uv.height;
  image.format = core::ImageFormat::RGBA32_SFLOAT;
  image.pixels.resize(job.texels.size() * sizeof(glm::vec4));
  std::memcpy(image.pixels.data(), job.texels.data(), image.pixels.size());
  job.textures.push_back({instanceId, std::move(image)});
  ++job.nextInstance;
  job.nextRow = 0;
  job.currentHeight = 0;
  job.surface.clear();
  job.texels.clear();
  m_bakeStatus = "Baking " + std::to_string(job.nextInstance) + " / " +
                 std::to_string(job.receivers.size());
}

/**********************************************************/
void LightmapController::finishLightmapBake(BakeJob& job)
/**********************************************************/
{
  auto& resources = m_resources;
  scene::LightmapCache cache;
  cache.fingerprint = job.fingerprint;
  cache.resolution = uint32_t(job.resolution);
  cache.samples = uint32_t(job.samples);
  cache.bounces = uint32_t(job.bounces);
  cache.maxIrradiance = job.maxIrradiance;
  cache.misEnabled = job.misEnabled;
  cache.padding = job.padding;
  for (const auto& [meshId, mesh] : job.meshes)
    cache.meshes.push_back({lightmapName(resources.meshMap(), meshId), mesh.uv});
  for (const auto& texture : job.textures)
  {
    const auto meshId =
        resources.data().instances[texture.instanceIndex].meshIndex;
    cache.instances.push_back(
        {lightmapName(resources.instanceMap(), texture.instanceIndex),
         lightmapName(resources.meshMap(), meshId), texture.image});
  }
  scene::saveLightmapCache(m_lightmapCachePath, cache);
  resources.installLightmapTextures(std::move(job.textures));
  const auto skippedUvTriangles = job.skippedUvTriangles;
  m_bakedMisEnabled = job.misEnabled;
  finishBakeTiming();
  m_bakeJob.reset();
  m_bakedRevision = resources.contentRevision();
  m_bakedUvsRevision = m_preparedUvsRevision;
  m_bakeStatus = "Lightmap bake saved";
  if (skippedUvTriangles)
    m_bakeStatus += fmt::format(" ({} degenerate UV triangles skipped)",
                                skippedUvTriangles);
  LOGI("Lightmap bake saved to %s\n", m_lightmapCachePath.string().c_str());
  m_changed = true;
}

/**********************************************************/
void LightmapController::restoreLightmapCache()
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  try
  {
    auto& resources = m_resources;
    auto cache = scene::loadLightmapCache(
        m_lightmapCachePath, scene::lightmapFingerprint(resources));
    if (!cache)
    {
      if (std::filesystem::exists(m_lightmapCachePath))
      {
        m_bakeStatus = "Lightmap cache is stale; rebake required";
        LOGI("%s\n", m_bakeStatus.c_str());
      }
      return;
    }
    std::vector<scene::LightmapTextureUpload> textures;
    PreparedUvs prepared{scene::lightmapUvFingerprint(resources),
                         int(cache->resolution), cache->padding,
                         prepareCachedMeshes(resources, cache->meshes)};
    std::vector<scene::LightmapMeshUpload> meshes;
    meshes.reserve(prepared.meshes.size());
    for (const auto& [meshId, mesh] : prepared.meshes)
      meshes.push_back({meshId, mesh.payload});
    for (auto& instance : cache->instances)
    {
      auto it = resources.instanceMap().find(instance.name);
      auto mesh = resources.meshMap().find(instance.meshName);
      if (it == resources.instanceMap().end() ||
          mesh == resources.meshMap().end() ||
          it->second >= resources.data().instances.size() ||
          resources.data().instances[it->second].meshIndex != mesh->second ||
          (resources.data().instances[it->second].hit_group !=
               MaterialType::eDiffuse &&
           resources.data().instances[it->second].hit_group !=
               MaterialType::eGltfPbr))
        throw std::runtime_error(
            "Cached lightmap instance does not match scene");
      textures.push_back({it->second, std::move(instance.image)});
    }
    size_t receivers = 0;
    for (const auto& i : resources.data().instances)
      if (i.hit_group == MaterialType::eDiffuse ||
          i.hit_group == MaterialType::eGltfPbr)
        ++receivers;
    if (receivers != textures.size())
      throw std::runtime_error(
          "Cached lightmap receiver count does not match scene");
    m_backend.waitForIdle();
    resources.installLightmapMeshes(std::move(meshes));
    resources.installLightmapTextures(std::move(textures));
    m_preparedUvs = std::move(prepared);
    ++m_preparedUvsRevision;
    m_bakedUvsRevision = m_preparedUvsRevision;
    m_uvPreviewRevision.reset();
    m_bakedRevision = resources.contentRevision();
    m_bakedMisEnabled = cache->misEnabled;
    m_settings.resolution = int(cache->resolution);
    m_settings.samples = int(cache->samples);
    m_settings.bounces = int(cache->bounces);
    m_settings.maxIrradiance = cache->maxIrradiance;
    if (cache->misEnabled)
      m_settings.misEnabled = *cache->misEnabled;
    m_bakeStatus = "Loaded cached lightmaps";
    LOGI("Loaded cached lightmaps from %s\n",
         m_lightmapCachePath.string().c_str());
  }
  catch (const std::exception& e)
  {
    m_bakeStatus = std::string("Lightmap cache unavailable: ") + e.what();
    LOGW("%s\n", m_bakeStatus.c_str());
  }
}

/**********************************************************/
void LightmapController::restoreLightmapUvs()
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  try
  {
    auto& resources = m_resources;
    const auto fingerprint = scene::lightmapUvFingerprint(resources);
    auto cache = scene::loadLightmapUvCache(m_lightmapUvCachePath, fingerprint);
    if (!cache)
    {
      if (std::filesystem::exists(m_lightmapUvCachePath))
        LOGI("Lightmap UV cache is stale; generate UVs again\n");
      return;
    }
    std::set<MeshID> receiverMeshes;
    for (const auto& instance : resources.data().instances)
      if (instance.hit_group == MaterialType::eDiffuse ||
          instance.hit_group == MaterialType::eGltfPbr)
        receiverMeshes.insert(instance.meshIndex);
    PreparedUvs prepared{fingerprint, int(cache->resolution), cache->padding,
                         prepareCachedMeshes(resources, cache->meshes)};
    for (const auto& [meshId, mesh] : prepared.meshes)
      if (!receiverMeshes.erase(meshId))
        throw std::runtime_error(
            "Cached lightmap UV mesh does not match scene");
    if (!receiverMeshes.empty())
      throw std::runtime_error(
          "Cached lightmap UVs are missing receiver meshes");
    const bool sameBakedUvs = bakedUvsCurrent() && m_preparedUvs &&
                              sameLightmapUvs(*m_preparedUvs, prepared.meshes);
    if (!m_bakedRevision)
    {
      std::vector<scene::LightmapMeshUpload> meshes;
      meshes.reserve(prepared.meshes.size());
      for (const auto& [meshId, mesh] : prepared.meshes)
        meshes.push_back({meshId, mesh.payload});
      m_backend.waitForIdle();
      resources.installLightmapMeshes(std::move(meshes));
      resources.installLightmapTextures({});
    }
    m_settings.resolution = prepared.resolution;
    m_preparedUvs = std::move(prepared);
    ++m_preparedUvsRevision;
    if (sameBakedUvs)
      m_bakedUvsRevision = m_preparedUvsRevision;
    m_uvPreviewRevision.reset();
    m_bakeStatus = m_bakedRevision ? "Loaded cached lightmaps and UVs"
                                   : "Loaded cached lightmap UVs";
    LOGI("Loaded cached lightmap UVs from %s\n",
         m_lightmapUvCachePath.string().c_str());
  }
  catch (const std::exception& e)
  {
    LOGW("Lightmap UV cache unavailable: %s\n", e.what());
    if (!m_preparedUvs)
      m_bakeStatus = std::string("Lightmap UV cache unavailable: ") + e.what();
  }
}

/**********************************************************/
bool LightmapController::uvsCurrent()
/**********************************************************/
{
  if (!m_preparedUvs || m_preparedUvs->meshes.empty())
    return false;
  auto& resources = m_resources;
  const auto revision = resources.contentRevision();
  if (!m_uvPreviewRevision || *m_uvPreviewRevision != revision)
  {
    try
    {
      m_uvPreviewValid =
          scene::lightmapUvFingerprint(resources) == m_preparedUvs->fingerprint;
    }
    catch (const std::exception& e)
    {
      m_uvPreviewValid = false;
      LOGW("Cannot validate lightmap UV preview: %s\n", e.what());
    }
    m_uvPreviewRevision = revision;
  }
  return m_uvPreviewValid;
}

}  // namespace scene
