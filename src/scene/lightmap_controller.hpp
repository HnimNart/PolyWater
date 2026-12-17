#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "lightmap/lightmap_params.hpp"
#include "lightmap/lightmap_surface.hpp"
#include "lightmap/lightmap_uv.hpp"
#include "resources/light_resource_manager.hpp"
#include "resources/scene_resources.hpp"

namespace scene
{

class LightmapController
{
public:
  struct Backend
  {
    std::function<size_t()> availableTextures;
    std::function<void()> waitForIdle;
    std::function<std::vector<glm::vec4>(const LightmapBakeParams&)> bake;
  };

  struct Settings
  {
    int resolution = 128;
    int samples = 1024;
    int bounces = 4;
    int rowsPerStep = 1024;
    float maxIrradiance = 1.0f;
    bool misEnabled = true;
    bool denoise = false;
    float denoiseStrength = 0.5f;
  };

  struct PreparedMesh
  {
    LightmapGeometry geometry;
    LightmapUvMesh uv;
    OptimizedPayload payload;
  };

  struct PreparedUvs
  {
    std::string fingerprint;
    int resolution = 0;
    uint32_t padding = 4;
    std::map<MeshID, PreparedMesh> meshes;
  };

  struct Progress
  {
    float uvs;
    float bake;
  };

  struct BakeTiming
  {
    double elapsedSeconds = 0.0;
    double backendSeconds = 0.0;
    double lastStepSeconds = 0.0;
    size_t steps = 0;
    bool running = false;
  };

  LightmapController(SceneResourcesManager& resources, Backend backend);
  ~LightmapController();

  void reset();
  void load(const std::filesystem::path& scenePath);
  void requestUvs();
  void requestBake();
  void cancel();
  bool update();
  bool uvsCurrent();

  /**********************************************************/
  Settings& settings()
  /**********************************************************/
  {
    return m_settings;
  }
  /**********************************************************/
  const PreparedUvs* preparedUvs() const
  /**********************************************************/
  {
    return m_preparedUvs ? &*m_preparedUvs : nullptr;
  }
  /**********************************************************/
  uint64_t preparedUvsRevision() const
  /**********************************************************/
  {
    return m_preparedUvsRevision;
  }
  /**********************************************************/
  bool active() const
  /**********************************************************/
  {
    return m_bakeJob.has_value();
  }
  /**********************************************************/
  bool bakeStale() const
  /**********************************************************/
  {
    return m_bakedRevision &&
           (*m_bakedRevision != m_resources.contentRevision() ||
            (m_bakedMisEnabled && *m_bakedMisEnabled != m_settings.misEnabled));
  }
  /**********************************************************/
  bool bakedUvsCurrent() const
  /**********************************************************/
  {
    return m_bakedUvsRevision && *m_bakedUvsRevision == m_preparedUvsRevision;
  }
  std::optional<Progress> progress() const;
  std::optional<BakeTiming> bakeTiming() const;
  /**********************************************************/
  const std::string& status() const
  /**********************************************************/
  {
    return m_bakeStatus;
  }

private:
  struct BakeJob
  {
    struct UvProgress
    {
      std::atomic<int> percent{0};
      std::atomic<bool> cancel{false};
    };
    uint64_t revision = 0;
    std::string fingerprint;
    std::string uvFingerprint;
    int resolution = 128;
    int samples = 1024;
    int bounces = 4;
    uint32_t rowsPerStep = 32;
    float maxIrradiance = 1.0f;
    bool misEnabled = true;
    bool denoise = false;
    float denoiseStrength = 0.5f;
    uint32_t padding = 4;
    std::map<MeshID, PreparedMesh> meshes;
    std::vector<MeshID> meshIds;
    size_t nextMesh = 0;
    std::shared_ptr<UvProgress> uvProgress;
    std::future<PreparedMesh> uvTask;
    std::vector<InstanceID> receivers;
    std::vector<LightmapTextureUpload> textures;
    size_t nextInstance = 0;
    size_t skippedUvTriangles = 0;
    uint32_t nextRow = 0;
    uint32_t currentHeight = 0;
    std::vector<LightmapSurfaceSample> surface;
    std::vector<glm::vec4> texels;
    bool cancelled = false;
  };

  void beginUvGeneration();
  void beginBake();
  BakeJob createBakeJob() const;
  void stepLightmapBake();
  void stepUvGeneration(BakeJob& job);
  void startUvGenerationTask(BakeJob& job);
  void collectUvGenerationTask(BakeJob& job);
  void finishUvGeneration(BakeJob& job);
  void stepCurrentLightmapInstance(BakeJob& job);
  void prepareLightmapSurface(BakeJob& job, InstanceID instanceId,
                              const shaderio::Instance& instance,
                              const PreparedMesh& mesh);
  bool bakeLightmapRows(BakeJob& job, const PreparedMesh& mesh);
  void finishLightmapInstance(BakeJob& job, InstanceID instanceId,
                              const PreparedMesh& mesh);
  void finishLightmapBake(BakeJob& job);
  void prepareLightmapBake(BakeJob& job);
  void finishBakeTiming();
  void saveLightmapUvs(const BakeJob& job);
  void restoreLightmapCache();
  void restoreLightmapUvs();

  SceneResourcesManager& m_resources;
  Backend m_backend;
  Settings m_settings;
  std::optional<PreparedUvs> m_preparedUvs;
  uint64_t m_preparedUvsRevision = 0;
  std::optional<uint64_t> m_uvPreviewRevision;
  bool m_uvPreviewValid = false;
  std::optional<BakeJob> m_bakeJob;
  std::optional<BakeTiming> m_bakeTiming;
  std::chrono::steady_clock::time_point m_bakeStart;
  bool m_uvRequested = false;
  bool m_bakeRequested = false;
  bool m_changed = false;
  std::string m_bakeStatus;
  std::optional<uint64_t> m_bakedRevision;
  std::optional<bool> m_bakedMisEnabled;
  std::optional<uint64_t> m_bakedUvsRevision;
  std::filesystem::path m_lightmapCachePath;
  std::filesystem::path m_lightmapUvCachePath;
};

}  // namespace scene
