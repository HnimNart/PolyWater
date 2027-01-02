#include "asset_widgets.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cfloat>

#include "core/string_utils.hpp"

namespace
{

/**********************************************************/
bool deleteAssetButton(const char* label, const std::string* name, size_t users,
                       const char* consequence)
/**********************************************************/
{
  std::string question;
  if (users > 0)
  {
    question = fmt::format("Delete \"{}\"?\n{}: {}", name ? *name : "",
                           consequence, users);
  }
  return app::deleteButton(label, question);
}

}  // namespace

namespace app
{

/**********************************************************/
const std::string*
findName(const std::unordered_map<std::string, uint32_t>& names, uint32_t id)
/**********************************************************/
{
  const auto it = std::ranges::find(names, id, [](const auto& item)
                                    { return item.second; });
  return it != names.end() ? &it->first : nullptr;
}

/**********************************************************/
std::vector<const std::string*>
namesById(const std::unordered_map<std::string, uint32_t>& names)
/**********************************************************/
{
  std::vector<const std::string*> byId;
  for (const auto& [name, id] : names)
  {
    if (id >= byId.size())
    {
      byId.resize(id + 1);
    }
    // Textures can have several names: keep the one that findName() returns
    if (!byId[id])
    {
      byId[id] = &name;
    }
  }
  return byId;
}

/**********************************************************/
void NameFilter::render(const char* hint)
/**********************************************************/
{
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##Search", hint, m_text, IM_ARRAYSIZE(m_text));
}

/**********************************************************/
bool NameFilter::passes(const std::string& name) const
/**********************************************************/
{
  if (m_text[0] == '\0')
  {
    return true;
  }
  std::string text = m_text;
  std::string lowerName = name;
  core::toLower(text);
  core::toLower(lowerName);
  return lowerName.find(text) != std::string::npos;
}

/**********************************************************/
bool deleteButton(const char* label, const std::string& question)
/**********************************************************/
{
  ImGui::PushID(label);
  bool confirmed = false;
  if (ImGui::Button(label))
  {
    confirmed = question.empty();
    if (!confirmed)
    {
      ImGui::OpenPopup("Confirm");
    }
  }
  if (ImGui::BeginPopup("Confirm"))
  {
    ImGui::TextUnformatted(question.c_str());
    confirmed = ImGui::Button("Delete");
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || confirmed)
    {
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return confirmed;
}

/**********************************************************/
bool deleteMeshButton(const scene::SceneResourcesManager& resources, MeshID id)
/**********************************************************/
{
  return deleteAssetButton("Delete Mesh", findName(resources.meshMap(), id),
                           resources.countInstances(id),
                           "Instances that are deleted with it");
}

/**********************************************************/
bool deleteTextureButton(const scene::SceneResourcesManager& resources,
                         TextureID id)
/**********************************************************/
{
  return deleteAssetButton(
      "Delete Texture", findName(resources.textureMap(), id),
      resources.countMaterials(id), "Materials that lose their texture");
}

}  // namespace app
