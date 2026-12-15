#include "render_editor.hpp"

#include <imgui.h>

#include <climits>

#include "property_editor.hpp"
#include "shaders/shared/structs.h"

namespace app
{

// Human-readable labels for each RenderOutput value (order must match the enum)
static constexpr const char* kOutputNames[RenderOutput::Count] = {
    "Linear (HDR raw)",      // Linear = 0
    "ToneMapped (SDR)",      // ToneMapped = 1
    "Accum Linear (HDR)",    // AccumLinear = 2
    "Denoised (HDR)",        // Denoised = 3
    "Albedo",                // Albedo = 4
    "Normal (World-space)",  // Normal = 5
    "Depth Buffer",          // DepthBuffer = 6
    "Swapchain",             // Swapchain = 7
};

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
    PE::entry("Output",
              [&]()
              {
                int current = static_cast<int>(m_currentOutput);
                if (ImGui::BeginCombo("##output", kOutputNames[current]))
                {
                  for (int i = 0; i < RenderOutput::Count; ++i)
                  {
                    bool isSelected = (current == i);
                    if (ImGui::Selectable(kOutputNames[i], isSelected))
                    {
                      m_currentOutput = static_cast<RenderOutput>(i);
                    }
                    if (isSelected)
                      ImGui::SetItemDefaultFocus();
                  }
                  ImGui::EndCombo();
                }
                return false;
              });

    // ---- Mode-specific parameters ----
    if (currentMode == "PathTracing")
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
      // Handles both "Raster" and "Meshlet" modes (or any other raster-based
      // graph)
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
