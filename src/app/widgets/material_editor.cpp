#include "material_editor.hpp"

#include <imgui.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "asset_widgets.hpp"
#include "glm/gtc/type_ptr.hpp"
#include "property_editor.hpp"
#include "shaders/shared/structs.h"

namespace app
{

/**********************************************************/
bool materialFields(shaderio::Material& mat,
                    const scene::SceneResourcesManager& resources,
                    const std::function<void(TextureID)>& goTo)
/**********************************************************/
{
  namespace PE = app;
  bool changed =
      PE::ColorEdit4("Base Color", glm::value_ptr(mat.baseColorFactor));
  changed |= PE::SliderFloat("Metallic", &mat.metallicFactor, 1e-4f, 1.0f);
  changed |= PE::SliderFloat("Roughness", &mat.roughnessFactor, 1e-3f, 1.0f);
  changed |=
      PE::SliderFloat3("Emission", glm::value_ptr(mat.emission), 0.0F, 100.F);
  changed |=
      PE::SliderFloat3("IOR (Spectral)", glm::value_ptr(mat.ior), 1.0f, 2.5f);
  changed |=
      PE::SliderFloat3("Extinction", glm::value_ptr(mat.sigma_t), 0.0f, 100.0f);
  changed |=
      PE::SliderFloat3("Asymmetry", glm::value_ptr(mat.asymmetry), 0.0f, 1.0f);

  const auto& textures = resources.textureMap();
  const auto textureItems = [&textures]
  {
    std::vector<std::pair<std::string, int>> items(textures.begin(),
                                                   textures.end());
    std::ranges::sort(items);
    items.insert(items.begin(), {"None", -1});
    return items;
  };
  const auto textureCombo = [&](const char* label, int& index)
  {
    const std::string* texture =
        index > 0 ? findName(textures, static_cast<TextureID>(index)) : nullptr;
    std::function<void()> goToTexture;
    if (texture)
    {
      goToTexture = [&goTo, id = static_cast<TextureID>(index)] { goTo(id); };
    }
    return nameCombo(label, texture ? *texture : "None", index, textureItems,
                     goToTexture);
  };
  changed |= textureCombo("Base Color Texture", mat.baseColorTextureIndex);
  changed |= textureCombo("Normal Texture", mat.normalTextureIndex);
  if (mat.normalTextureIndex > 0)
  {
    changed |= PE::SliderFloat("Normal Scale", &mat.normalScale, 0.0f, 2.0f);
  }
  changed |= textureCombo("Metallic Roughness Texture",
                          mat.metallicRoughnessTextureIndex);
  changed |= PE::SliderFloat("Alpha Cutoff", &mat.alphaCutoff, 0.0f, 1.0f,
                             "%.2f", ImGuiSliderFlags_None,
                             "Cuts holes where the base color has less alpha "
                             "than this. 0 turns it off.");

  changed |= PE::SliderFloat("Checker Squares", &mat.checkerScale, 0.0f, 64.0f,
                             "%.0f", ImGuiSliderFlags_None,
                             "Checkerboard squares across the UV range. 0 "
                             "turns it off.");
  if (mat.checkerScale > 0.0f)
  {
    changed |=
        PE::ColorEdit3("Checker Color", glm::value_ptr(mat.checkerColor));
  }
  return changed;
}

}  // namespace app
