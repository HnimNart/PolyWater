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
    {RenderOutput::DepthBuffer, "Depth Buffer"},
    {RenderOutput::Swapchain, "Swapchain"},
};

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

      bool depthPrepass = params.depthPrepassEnabled != 0;
      if (PE::Checkbox("Depth Prepass", &depthPrepass))
      {
        params.depthPrepassEnabled = depthPrepass ? 1 : 0;
        hasChanged = true;
      }

      hasChanged |= PE::SliderInt(
          "Shadow Grid Samples", &params.shadowSamples, 0, 8, "%d", 0,
          "Stratified grid size per light (NxN rays per punctual/area light)");
      hasChanged |= PE::SliderInt(
          "Environment Samples", &params.environmentSamples, 0, 64, "%d", 0,
          "Rays per pixel for environment lighting. More samples reduce noise; "
          "0 uses the original ambient approximation.");
      bool denoiserOn = (params.shadowDenoiserEnabled != 0);
      if (PE::Checkbox("Shadow Denoiser", &denoiserOn))
      {
        params.shadowDenoiserEnabled = denoiserOn ? 1 : 0;
        hasChanged = true;
      }
      if (denoiserOn)
      {
        hasChanged |= PE::SliderInt(
            "Denoise Passes", &params.shadowDenoisePasses, 1, 7, "%d", 0,
            "Number of a-trous wavelet passes (steps 1..2^(N-1))");
        hasChanged |= PE::SliderFloat(
            "Spatial Sigma", &params.shadowDenoiseSpatialSigma, 0.5f, 10.0f,
            "%.2f", 0, "Gaussian spatial falloff per pass (higher = blurrier)");
        hasChanged |= PE::SliderFloat(
            "Normal Power", &params.shadowDenoiseNormalPower, 0.0f, 32.0f,
            "%.1f", 0, "Edge-stopping exponent for surface normals");
        hasChanged |= PE::SliderFloat(
            "Depth Scale", &params.shadowDenoiseDepthScale, 0.5f, 50.0f, "%.2f",
            0, "Depth tolerance multiplier (higher = blurrier)");
      }
    }

    PE::end();
  }

  return hasChanged;
}

}  // namespace app
