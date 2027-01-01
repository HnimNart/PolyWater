#include "light_editor.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

#include <glm/ext/quaternion_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "backend/interfaces/device_assets_interface.hpp"
#include "core/camera.hpp"
#include "core/image.hpp"
#include "light_gizmo.hpp"
#include "property_editor.hpp"
#include "shaders/shared/structs.h"

namespace
{

constexpr float kMinDirectionLength = 1e-4f;
constexpr const char* kLightTypeNames[] = {"Point", "Spot", "Directional",
                                           "Area"};
constexpr int kPunctualTypeCount = 3;  // Without area lights

}  // namespace

namespace app
{

/**********************************************************/
bool lightFields(shaderio::PunctualLight& light, CachedField& direction)
/**********************************************************/
{
  namespace PE = app;
  bool changed = false;
  int type = static_cast<int>(light.type);
  if (PE::Combo("Type", &type, kLightTypeNames, kPunctualTypeCount))
  {
    light.type = static_cast<shaderio::LightType>(type);
    changed = true;
  }

  if (light.type != shaderio::LightType::eDirectional)
  {
    changed |= PE::DragFloat3("Position", glm::value_ptr(light.position), 0.1f);
  }

  if (light.type != shaderio::LightType::ePoint)
  {
    if (direction.stored != glm::vec4(light.direction, 0.0f))
    {
      direction.stored = glm::vec4(light.direction, 0.0f);
      direction.shown = light.direction;
    }
    // The numbers are kept as typed, only the light gets the unit vector
    if (PE::SliderFloat3("Direction", glm::value_ptr(direction.shown), -1.0f,
                         1.0f) &&
        glm::length(direction.shown) > kMinDirectionLength)
    {
      light.direction = glm::normalize(direction.shown);
      direction.stored = glm::vec4(light.direction, 0.0f);
      changed = true;
    }
  }

  changed |= PE::DragFloat("Intensity", &light.intensity, 1.0f, 0.0f, 10000.0f,
                           "%.2f");
  changed |= PE::ColorEdit3("Color", glm::value_ptr(light.color));
  if (light.type == shaderio::LightType::eSpot)
  {
    changed |= PE::SliderAngle("Cone Angle", &light.coneAngle, 0.0f, 90.0f);
  }
  return changed;
}

/**********************************************************/
void LightEditor::renderGizmos(std::span<const shaderio::PunctualLight> lights,
                               const core::CameraManipulator& camera,
                               ImVec2 viewportMin, ImVec2 viewportSize)
/**********************************************************/
{
  // Matches the modifiers exactly, because Ctrl+Shift+L toggles the log
  if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_L) &&
      !ImGui::GetIO().WantTextInput)
  {
    m_showGizmos = !m_showGizmos;
  }

  if (!m_showGizmos)
  {
    return;
  }
  const glm::mat4 viewProj =
      camera.getPerspectiveMatrix() * camera.getViewMatrix();
  drawLights(lights, viewProj, viewportMin, viewportSize);
}

/**********************************************************/
void LightEditor::render(scene::SceneResourcesManager& resources,
                         const std::shared_ptr<IDeviceAssets>& deviceResources)
/**********************************************************/
{
  shaderio::Light environment = resources.sceneInfo().light;
  namespace PE = app;

  bool environmentChanged = false;

  // Environment Type Selection (Radio Buttons)
  if (PE::begin("EnvTypeTable"))
  {
    if (PE::RadioButton("Physical Sky", environment.useSky))
    {
      environment.useSky = true;
      environment.useEnv = false;
      environmentChanged = true;
    }
    if (environment.envmapLight.totalSum > 0 &&
        PE::RadioButton("HDR Environment", environment.useEnv))
    {
      environment.useEnv = true;
      environment.useSky = false;
      environmentChanged = true;
    }
    bool useSolid = !environment.useSky && !environment.useEnv;
    if (PE::RadioButton("Solid Color", useSolid))
    {
      environment.useSky = false;
      environment.useEnv = false;
      environmentChanged = true;
    }
    PE::end();
  }

  ImGui::Separator();

  // Specific Settings based on selection
  if (environment.useSky)
  {
    if (m_skyEditor.renderSimpleParameters(environment.skySimpleParam))
    {
      environmentChanged = true;
    }
  }
  else if (environment.useEnv)
  {
    auto& env = environment.envmapLight;
    if (PE::begin("EnvParamsTable"))
    {
      const core::Image& envmapImage = resources.getEnvmap();
      TextureID textureToDelete = -1;

      // --- PREVIEW SECTION ---
      PE::entry("Preview",
                [&]()
                {
                  ImTextureID gpuHandle =
                      deviceResources->getTextureHandle(env.envTextureIdx);
                  if (gpuHandle)
                  {
                    float ratio = (env.dims.x > 0)
                                      ? (float) env.dims.y / (float) env.dims.x
                                      : 0.5f;
                    float width =
                        std::min(ImGui::GetContentRegionAvail().x, 300.0f);
                    ImGui::Image(gpuHandle, ImVec2(width, width * ratio),
                                 {0, 0}, {1, 1}, {1, 1, 1, 1}, {0, 0, 0, 0.3f});
                  }
                  else
                  {
                    ImGui::TextColored({1, 0.3f, 0.3f, 1}, "No GPU Texture");
                  }
                  return false;
                });

      // --- PARAMETERS ---
      if (PE::DragFloat("Intensity", &env.scale, 0.1f, 0.0f, 10.0f))
      {
        environmentChanged = true;
      }

      if (PE::DragFloat("Rotation (Azimuth)", &env.rotationAzimuthDegree, 1.0f,
                        0.0f, 360.0f))
      {
        env.rotation = glm::rotate(glm::mat4(1.0f),
                                   glm::radians(env.rotationAzimuthDegree),
                                   glm::vec3(0, 1, 0));
        environmentChanged = true;
      }

      // --- TECHNICAL INFO ---
      if (PE::treeNode("Technical Info"))
      {
        PE::Text("Resolution", "%u x %u", env.dims.x, env.dims.y);
        PE::Text("Tex Index", "%d", env.envTextureIdx);
        PE::Text("Integral", "%.4f", env.totalSum);
        PE::Text("Format", "%s", core::formatToString(envmapImage.format));
        PE::treePop();
      }

      // --- ACTIONS ---
      if (PE::Button("Reload Map", ImVec2(-1, 0)))
      {
        environmentChanged = true;
      }

      PE::entry(
          "Management",
          [&]()
          {
            ImGui::PushStyleColor(ImGuiCol_Button, {0.5f, 0.1f, 0.1f, 1.0f});
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                  {0.7f, 0.1f, 0.1f, 1.0f});
            if (ImGui::Button("Delete Environment Map", ImVec2(-FLT_MIN, 0)))
            {
              textureToDelete = env.envTextureIdx;
            }
            ImGui::PopStyleColor(2);
            return false;
          });

      PE::end();

      // Handle deletion after PE::end to avoid modifying resources mid-layout
      if (textureToDelete != -1)
      {
        if (!resources.destroyTexture(textureToDelete))
        {
          printf("Failed to destroy environment map texture: %d\n",
                 textureToDelete);
        }
        else
        {
          env.totalSum = 0;
          environment.useEnv = false;
          environment.useSky = true;
        }
        environmentChanged = true;
      }
    }
  }
  else
  {
    if (PE::begin("SolidColorTable"))
    {
      if (PE::ColorEdit3("Background Color",
                         (float*) &environment.backgroundColor))
      {
        environmentChanged = true;
      }
      PE::end();
    }
  }

  if (environmentChanged)
  {
    resources.setEnvironment(environment);
  }

  // Punctual Lights Section
  std::vector<shaderio::PunctualLight> lights = resources.getPunctualLights();
  char punctualHeader[64];
  std::snprintf(punctualHeader, sizeof(punctualHeader),
                "Punctual Lights (%d/%d)##PunctualLights",
                static_cast<int>(lights.size()), MAX_LIGHTS);

  if (ImGui::TreeNodeEx(punctualHeader, ImGuiTreeNodeFlags_DefaultOpen))
  {
    bool lightsChanged = false;
    ImGui::Checkbox("Show Light Gizmos (Ctrl+L)###ShowLightGizmos",
                    &m_showGizmos);

    if (lights.size() < MAX_LIGHTS && ImGui::Button("+ Add Light"))
    {
      auto& newLight = lights.emplace_back();
      newLight.type = shaderio::LightType::ePoint;
      newLight.position = glm::vec3(0.0f, 3.0f, 0.0f);
      newLight.direction = glm::vec3(0.0f, -1.0f, 0.0f);
      newLight.color = glm::vec3(1.0f);
      newLight.intensity = 10.0f;
      newLight.coneAngle = glm::radians(45.0f);
      lightsChanged = true;
    }

    if (lights.size() < MAX_LIGHTS)
      ImGui::SameLine();

    const bool reload = ImGui::Button("Reload Lights");

    int removeIndex = -1;

    for (int i = 0; i < static_cast<int>(lights.size()); ++i)
    {
      ImGui::PushID(i);
      auto& light = lights[i];
      int typeIdx = std::clamp(static_cast<int>(light.type), 0, 3);

      char lightLabel[64];
      std::snprintf(lightLabel, sizeof(lightLabel), "Light %d (%s)", i,
                    kLightTypeNames[typeIdx]);

      ImGuiTreeNodeFlags flags = (lights.size() == 1)
                                     ? ImGuiTreeNodeFlags_DefaultOpen
                                     : ImGuiTreeNodeFlags_None;

      const bool open = ImGui::TreeNodeEx(lightLabel, flags);
      const ImGuiStyle& style = ImGui::GetStyle();
      const float buttonWidth =
          ImGui::CalcTextSize("Remove").x + style.FramePadding.x * 2.0f;
      ImGui::SameLine(ImGui::GetContentRegionMax().x - buttonWidth);

      if (ImGui::SmallButton("Remove"))
      {
        removeIndex = i;
      }

      if (open)
      {
        if (PE::begin("LightTable"))
        {
          if (lightFields(light, m_directions[i]))
          {
            lightsChanged = true;
          }
          PE::end();
        }

        ImGui::TreePop();
      }
      ImGui::PopID();
    }

    if (removeIndex >= 0)
    {
      lights.erase(lights.begin() + removeIndex);
      lightsChanged = true;
    }
    if (lightsChanged)
    {
      resources.setPunctualLights(std::move(lights));
    }
    if (reload)
    {
      resources.reloadLights();
    }

    ImGui::TreePop();
  }

  // Area Lights Section
  const shaderio::AreaLight& areaLight = resources.sceneInfo().light.areaLight;
  char areaHeader[64];
  std::snprintf(areaHeader, sizeof(areaHeader),
                "Area Lights (%u tris)##AreaLights", areaLight.nTriangles);
  if (ImGui::TreeNodeEx(areaHeader))
  {
    if (PE::begin("AreaLightSummaryTable"))
    {
      PE::Text("Triangles", "%u", areaLight.nTriangles);
      PE::Text("Total Power", "%.2f", areaLight.totalSum);
      PE::end();
    }

    const auto& instances = resources.getInstances();
    const auto& materials = resources.getMaterials();
    for (const auto& [instName, instId] : resources.instanceMap())
    {
      if (instId >= instances.size())
        continue;
      const auto& inst = instances[instId];
      if (inst.hit_group != MaterialType::eEmissive)
        continue;
      if (inst.materialIndex >= materials.size())
        continue;

      ImGui::PushID(static_cast<int>(instId));
      if (ImGui::TreeNode(instName.c_str()))
      {
        if (PE::begin("AreaLightInstTable"))
        {
          shaderio::Material mat = materials[inst.materialIndex];
          if (PE::DragFloat3("Emission", glm::value_ptr(mat.emission), 0.1f,
                             0.0f, 1000.0f))
          {
            resources.setMaterial(inst.materialIndex, mat);
          }
          PE::end();
        }
        ImGui::TreePop();
      }
      ImGui::PopID();
    }

    ImGui::TreePop();
  }
}

}  // namespace app
