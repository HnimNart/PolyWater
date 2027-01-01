#include "render_editor.hpp"

#include <imgui.h>

#include <climits>

#include "property_editor.hpp"
#include "renderer/graph_features.hpp"
#include "shaders/shared/structs.h"

namespace app
{

struct OutputOption
{
  RenderOutput output;
  const char* name;
};

static constexpr OutputOption kOutputOptions[] = {
    {RenderOutput::Linear, "Linear (HDR raw)"},
    {RenderOutput::ToneMapped, "ToneMapped (SDR)"},
    {RenderOutput::AccumLinear, "Accum Linear (HDR)"},
    {RenderOutput::Denoised, "Denoised (HDR)"},
    {RenderOutput::Albedo, "Albedo"},
    {RenderOutput::Normal, "Normal (World-space)"},
    {RenderOutput::ShadowRatio, "Shadow Buffer"},
    {RenderOutput::SkyLight, "Sky Light"},
    {RenderOutput::DepthBuffer, "Depth Buffer"},
    {RenderOutput::Swapchain, "Swapchain"},
};

// In the order of ImageDenoiser
static constexpr const char* kImageDenoiserNames[] = {"vk_oidn (Vulkan)",
                                                      "Intel OIDN (CUDA)"};

/**********************************************************/
const char* outputName(RenderOutput output)
/**********************************************************/
{
  for (const OutputOption& option : kOutputOptions)
    if (option.output == output)
      return option.name;
  return "Unknown";
}

/**********************************************************/
bool renderShadowDenoiseSettings(ShadowDenoiseSettings& settings)
/**********************************************************/
{
  namespace PE = app;
  bool hasChanged = PE::Checkbox("Shadow Denoiser", &settings.enabled);
  if (!settings.enabled)
    return hasChanged;

  hasChanged |= PE::SliderInt(
      "Denoise Passes", &settings.passes, 1, 7, "%d", 0,
      "Each pass doubles the sample spacing. Try Spatial Sigma first.");
  hasChanged |= PE::SliderFloat(
      "Spatial Sigma", &settings.spatialSigma, 0.5f, 8.0f, "%.2f", 0,
      "Blur width in pixels (higher = smoother, softer and slower)");
  return hasChanged;
}

/**********************************************************/
bool RenderEditor::render(scene::SceneResourcesManager& resources,
                          IRenderer* renderer)
/**********************************************************/
{
  namespace PE = app;
  bool hasChanged = false;

  if (PE::begin("RenderModeTable"))
  {
    // ---- Render mode selection ----
    std::string currentMode = renderer->getCurrentMode();
    const std::vector<std::string> availableModes =
        renderer->getAvaliableModes();

    if (PE::entry("Mode",
                  [&]()
                  {
                    bool changed = false;
                    if (ImGui::BeginCombo("##mode", currentMode.c_str()))
                    {
                      for (const std::string& mode : availableModes)
                      {
                        bool isSelected = (currentMode == mode);
                        if (ImGui::Selectable(mode.c_str(), isSelected))
                        {
                          currentMode = mode;
                          renderer->setRenderMode(currentMode);
                          resources.setDirty(true);
                          changed = true;
                        }
                        if (isSelected)
                          ImGui::SetItemDefaultFocus();
                      }
                      ImGui::EndCombo();
                    }
                    return changed;
                  }))
    {
      hasChanged = true;
    }

    // ---- Output buffer selection ----
    const PipelineTraits& traits = renderer->pipelineTraits();
    if (!isOutputAvailable(traits, m_currentOutput))
      m_currentOutput = RenderOutput::ToneMapped;

    PE::entry("Output",
              [&]()
              {
                if (ImGui::BeginCombo("##output", outputName(m_currentOutput)))
                {
                  for (const OutputOption& option : kOutputOptions)
                  {
                    if (!isOutputAvailable(traits, option.output))
                      continue;
                    bool isSelected = (m_currentOutput == option.output);
                    if (ImGui::Selectable(option.name, isSelected))
                    {
                      m_currentOutput = option.output;
                    }
                    if (isSelected)
                      ImGui::SetItemDefaultFocus();
                  }
                  ImGui::EndCombo();
                }
                return false;
              });

    hasChanged |= ImGui::InputScalar("Seed", ImGuiDataType_U32,
                                     &renderer->renderParams().seed);

    // ---- Mode-specific parameters ----
    if (traits.accumulates)
    {
      shaderio::RenderParams& params = renderer->renderParams();
      hasChanged |= PE::DragInt("Samples", &params.nSamples, 1.0F, 0, 1024);
      hasChanged |=
          PE::DragInt("Max Bounces", &params.maxBounces, 1.0F, 0, 1024);
      bool misEnabled = params.misEnabled != 0;
      if (PE::Checkbox("Multiple Importance Sampling", &misEnabled))
      {
        params.misEnabled = misEnabled ? 1 : 0;
        hasChanged = true;
      }
      int maxFrames = renderer->maxFrames();
      if (PE::InputIntClamped("Max Frames", &maxFrames, 0, INT_MAX, 1, 100, 0,
                              "0 means unlimited. Changing the limit preserves "
                              "the current accumulation."))
      {
        renderer->setMaxFrames(maxFrames);
      }

      bool denoiseEnabled = renderer->denoise();
      if (PE::Checkbox("Denoise", &denoiseEnabled))
      {
        renderer->setDenoise(denoiseEnabled);
      }
      // Also shown when off, as an unsupported denoiser turns itself off
      int denoiser = static_cast<int>(renderer->imageDenoiser());
      if (PE::Combo("Denoiser", &denoiser, kImageDenoiserNames,
                    IM_ARRAYSIZE(kImageDenoiserNames), -1,
                    "Both give nearly the same image. The Vulkan version is "
                    "faster. Switching restarts the accumulation."))
      {
        renderer->setImageDenoiser(static_cast<ImageDenoiser>(denoiser));
      }
      if (denoiseEnabled)
      {
        int denoiseInterval = renderer->denoiseInterval();
        if (PE::SliderInt("Denoise Every", &denoiseInterval, 1, 64, "%d frames",
                          ImGuiSliderFlags_AlwaysClamp,
                          "Denoising takes GPU time, so it runs once per "
                          "this many frames. The first frame and the last one "
                          "before Max Frames are always denoised."))
        {
          renderer->setDenoiseInterval(denoiseInterval);
        }
      }

      if (PE::Button("Reset Accumulation", ImVec2(-1.0f, 0.0f)))
      {
        hasChanged = true;
      }
    }
    else
    {
      shaderio::RasterParams& params = renderer->rasterParams();
      if (PE::Checkbox("Wireframe Mode", (bool*) &params.wireframe))
      {
        hasChanged = true;
      }
      if (params.wireframe)
      {
        if (PE::SliderFloat("Line Width", &params.wireframeLineWidth, 0.1f,
                            10.0f))
        {
          hasChanged = true;
        }
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f),
                           "Note: Wide lines require hardware support.");
      }

      RasterSettings& settings = renderer->rasterSettings();
      hasChanged |= PE::Checkbox("Depth Prepass", &settings.depthPrepass);
      hasChanged |= PE::Checkbox("TAA", &settings.taa,
                                 "Smooths edges over several frames");

      hasChanged |= PE::SliderInt(
          "Shadow Grid Samples", &params.shadowSamples, 0, 8, "%d", 0,
          "Stratified grid size per light (NxN rays per punctual/area light)");
      hasChanged |= PE::SliderInt(
          "Environment Samples", &params.environmentSamples, 0, 64, "%d", 0,
          "Rays per pixel for environment lighting. More samples reduce noise; "
          "0 uses the original ambient approximation.");
    }

    if (traits.splitsLighting)
      hasChanged |= renderShadowDenoiseSettings(renderer->shadowDenoise());

    PE::end();
  }

  return hasChanged;
}

}  // namespace app
