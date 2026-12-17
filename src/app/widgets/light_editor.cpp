#include "light_editor.hpp"

#include <algorithm>
#include <cstdio>

#include <glm/ext/quaternion_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "core/image.hpp"
#include "property_editor.hpp"
#include "renderer/interfaces/device_assets_interface.hpp"
#include "shaders/shared/structs.h"

namespace app
{

/**********************************************************/
scene::LightChangedBitMask
LightEditor::render(scene::SceneResourcesManager& resources,
                    const std::shared_ptr<IDeviceAssets>& deviceResources)
/**********************************************************/
{
  shaderio::SceneInfo& sceneInfo = resources.sceneInfo();
  namespace PE = app;

  // Initialize as None (0)
  uint32_t mask = scene::LightChangedBitMask::NoneChanged;

  // Environment Type Selection (Radio Buttons)
  if (PE::begin("EnvTypeTable"))
  {
    if (PE::RadioButton("Physical Sky", sceneInfo.light.useSky))
    {
      sceneInfo.light.useSky = true;
      sceneInfo.light.useEnv = false;
      mask |= scene::LightChangedBitMask::EnvmapChanged;
    }
    if (sceneInfo.light.envmapLight.totalSum > 0 &&
        PE::RadioButton("HDR Environment", sceneInfo.light.useEnv))
    {
      sceneInfo.light.useEnv = true;
      sceneInfo.light.useSky = false;
      mask |= scene::LightChangedBitMask::EnvmapChanged;
    }
    bool useSolid = !sceneInfo.light.useSky && !sceneInfo.light.useEnv;
    if (PE::RadioButton("Solid Color", useSolid))
    {
      sceneInfo.light.useSky = false;
      sceneInfo.light.useEnv = false;
      mask |= scene::LightChangedBitMask::EnvmapChanged;
    }
    PE::end();
  }

  ImGui::Separator();

  // Specific Settings based on selection
  if (sceneInfo.light.useSky)
  {
    if (m_skyEditor.renderSimpleParameters(sceneInfo.light.skySimpleParam))
    {
      mask |= scene::LightChangedBitMask::EnvmapChanged;
    }
  }
  else if (sceneInfo.light.useEnv)
  {
    auto& env = sceneInfo.light.envmapLight;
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
        mask |= scene::LightChangedBitMask::EnvmapChanged;
      }

      if (PE::DragFloat("Rotation (Azimuth)", &env.rotationAzimuthDegree, 1.0f,
                        0.0f, 360.0f))
      {
        env.rotation = glm::rotate(glm::mat4(1.0f),
                                   glm::radians(env.rotationAzimuthDegree),
                                   glm::vec3(0, 1, 0));
        mask |= scene::LightChangedBitMask::EnvmapChanged;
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
        mask |= scene::LightChangedBitMask::EnvmapChanged;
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
          sceneInfo.light.useEnv = false;
          sceneInfo.light.useSky = true;
        }
        mask |= scene::LightChangedBitMask::EnvmapChanged;
      }
    }
  }
  else
  {
    if (PE::begin("SolidColorTable"))
    {
      if (PE::ColorEdit3("Background Color",
                         (float*) &sceneInfo.light.backgroundColor))
      {
        mask |= scene::LightChangedBitMask::EnvmapChanged;
      }
      PE::end();
    }
  }

  // Punctual Lights Section
  int lightCount = std::clamp(sceneInfo.light.punctual.numLights, 0, MAX_LIGHTS);
  char punctualHeader[64];
  std::snprintf(punctualHeader, sizeof(punctualHeader),
                "Punctual Lights (%d/%d)##PunctualLights", lightCount,
                MAX_LIGHTS);

  if (ImGui::TreeNodeEx(punctualHeader, ImGuiTreeNodeFlags_DefaultOpen))
  {
    ImGui::Checkbox("Show Light Gizmos", &m_showGizmos);

    if (lightCount < MAX_LIGHTS && ImGui::Button("+ Add Light"))
    {
      auto& newLight = sceneInfo.light.punctual.lights[lightCount];
      newLight = {};
      newLight.type = shaderio::LightType::ePoint;
      newLight.position = glm::vec3(0.0f, 3.0f, 0.0f);
      newLight.direction = glm::vec3(0.0f, -1.0f, 0.0f);
      newLight.color = glm::vec3(1.0f);
      newLight.intensity = 10.0f;
      newLight.coneAngle = glm::radians(45.0f);
      sceneInfo.light.punctual.numLights = lightCount + 1;
      lightCount = sceneInfo.light.punctual.numLights;
      mask |= scene::LightChangedBitMask::PunctualLightChanged;
    }

    if (lightCount < MAX_LIGHTS)
      ImGui::SameLine();

    if (ImGui::Button("Reload Lights"))
    {
      mask |= scene::LightChangedBitMask::All;
    }

    static constexpr const char* kLightTypeNames[] = {"Point", "Spot",
                                                      "Directional", "Area"};
    int removeIndex = -1;

    for (int i = 0; i < lightCount; ++i)
    {
      ImGui::PushID(i);
      auto& light = sceneInfo.light.punctual.lights[i];
      int typeIdx = std::clamp(static_cast<int>(light.type), 0, 3);

      char lightLabel[64];
      std::snprintf(lightLabel, sizeof(lightLabel), "Light %d (%s)", i,
                    kLightTypeNames[typeIdx]);

      ImGuiTreeNodeFlags flags = (i == 0 && lightCount == 1)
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
          int typeInt = static_cast<int>(light.type);
          if (PE::Combo("Type", &typeInt, "Point\0Spot\0Directional\0"))
          {
            light.type = (shaderio::LightType) typeInt;
            mask |= scene::LightChangedBitMask::PunctualLightChanged;
          }

          if (light.type != shaderio::LightType::eDirectional)
            if (PE::DragFloat3("Position", glm::value_ptr(light.position),
                               0.1f))
              mask |= scene::LightChangedBitMask::PunctualLightChanged;

          if (light.type != shaderio::LightType::ePoint)
            if (PE::SliderFloat3("Direction", glm::value_ptr(light.direction),
                                 -1.0f, 1.0f))
              mask |= scene::LightChangedBitMask::PunctualLightChanged;

          if (PE::DragFloat("Intensity", &light.intensity, 1.0f, 0.0f, 10000.0f,
                            "%.2f"))
          {
            mask |= scene::LightChangedBitMask::PunctualLightChanged;
          }
          if (PE::ColorEdit3("Color", glm::value_ptr(light.color)))
            mask |= scene::LightChangedBitMask::PunctualLightChanged;

          if (light.type == shaderio::LightType::eSpot)
            if (PE::SliderAngle("Cone Angle", &light.coneAngle, 0.0f, 90.0f))
              mask |= scene::LightChangedBitMask::PunctualLightChanged;

          PE::end();
        }

        ImGui::TreePop();
      }
      ImGui::PopID();
    }

    if (removeIndex >= 0)
    {
      for (int i = removeIndex; i < lightCount - 1; ++i)
      {
        sceneInfo.light.punctual.lights[i] = sceneInfo.light.punctual.lights[i + 1];
      }
      sceneInfo.light.punctual.numLights = std::max(0, lightCount - 1);
      mask |= scene::LightChangedBitMask::PunctualLightChanged;
    }

    ImGui::TreePop();
  }

  // Area Lights Section
  char areaHeader[64];
  std::snprintf(areaHeader, sizeof(areaHeader),
                "Area Lights (%u tris)##AreaLights",
                sceneInfo.light.areaLight.nTriangles);
  if (ImGui::TreeNodeEx(areaHeader))
  {
    if (PE::begin("AreaLightSummaryTable"))
    {
      PE::Text("Triangles", "%u", sceneInfo.light.areaLight.nTriangles);
      PE::Text("Total Power", "%.2f", sceneInfo.light.areaLight.totalSum);
      PE::end();
    }

    auto& instances = resources.getInstances();
    auto& materials = resources.getMaterials();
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
          auto& mat = materials[inst.materialIndex];
          if (PE::DragFloat3("Emission", glm::value_ptr(mat.emission), 0.1f,
                             0.0f, 1000.0f))
          {
            resources.onMaterialChange();
            mask |= scene::LightChangedBitMask::AreaLightChanged;
          }
          PE::end();
        }
        ImGui::TreePop();
      }
      ImGui::PopID();
    }

    ImGui::TreePop();
  }

  return static_cast<scene::LightChangedBitMask>(mask);
}

}  // namespace app
