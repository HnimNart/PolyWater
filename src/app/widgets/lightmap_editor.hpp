#pragma once

#include <optional>

#include "scene/lights/lightmap_controller.hpp"

namespace app
{

class LightmapEditor
{
public:
  void reset();
  bool render(scene::LightmapController& lightmaps,
              shaderio::RasterParams& rasterParams, glm::vec4& previewColor);
  void renderWindow(scene::LightmapController& lightmaps,
                    scene::SceneResourcesManager& resources,
                    IDeviceAssets& deviceResources);
  bool texelGridActive(scene::LightmapController& lightmaps);
  void failTexelGrid(const std::string& error);

private:
  bool m_showLightmapUvs = false;
  bool m_focusLightmapUvs = false;
  bool m_showLightmapTexelGrid = false;
  std::string m_texelGridError;
  std::optional<MeshID> m_uvPreviewMesh;
  std::optional<InstanceID> m_uvPreviewInstance;
  bool m_uvPreviewIrradiance = false;
  float m_uvPreviewExposure = 0.0f;
  bool m_uvPreviewEdges = false;
  float m_uvPreviewZoom = 1.0f;
};

}  // namespace app
