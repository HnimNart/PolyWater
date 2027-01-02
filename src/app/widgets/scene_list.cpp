#include "scene_list.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <map>
#include <string>

#include "light_editor.hpp"

namespace
{

constexpr const char* kMaterialPayload = "Material";

/**********************************************************/
std::string nameOrId(const std::vector<const std::string*>& names, uint32_t id)
/**********************************************************/
{
  return id < names.size() && names[id] ? *names[id] : std::to_string(id);
}

}  // namespace

namespace app
{

/**********************************************************/
std::optional<MaterialID> materialDropTarget()
/**********************************************************/
{
  std::optional<MaterialID> material;
  if (ImGui::BeginDragDropTarget())
  {
    if (const auto* payload = ImGui::AcceptDragDropPayload(kMaterialPayload))
    {
      material = *static_cast<const MaterialID*>(payload->Data);
    }
    ImGui::EndDragDropTarget();
  }
  return material;
}

/**********************************************************/
void SceneList::render(scene::SceneResourcesManager& resources,
                       SelectionEditor& selection,
                       const std::function<void()>& addMesh,
                       const std::function<void()>& addTexture)
/**********************************************************/
{
  using Type = Selection::Type;
  if (!ImGui::Begin("Scene"))
  {
    ImGui::End();
    return;
  }
  m_filter.render("Search the scene...");

  for (const Type type : {Type::eSceneInfo, Type::eCamera, Type::eEnvironment})
  {
    const std::string label =
        fmt::format("{} {}", selectionIcon(type), selectionKind(type));
    if (ImGui::Selectable(label.c_str(), selection.isSelected({.type = type})))
    {
      selection.select({.type = type});
    }
  }

  // The IDs of everything that has a name and passes the search
  const auto search = [this](const std::vector<const std::string*>& names)
  {
    std::vector<uint32_t> ids;
    for (uint32_t id = 0; id < names.size(); ++id)
    {
      if (names[id] && m_filter.passes(*names[id]))
      {
        ids.push_back(id);
      }
    }
    return ids;
  };
  const auto noDetail = [](uint32_t) { return Detail{}; };

  // --- Lights ---
  const auto& lights = resources.getPunctualLights();
  const Group lightGroup{
      .type = Type::ePunctualLight,
      .name = "Lights",
      .nameOf = [](uint32_t id) { return fmt::format("Light {}", id); },
      .detailOf = [&lights](uint32_t id)
      { return Detail{.text = lightTypeName(lights[id].type)}; }};
  std::vector<uint32_t> lightIds;
  for (uint32_t id = 0; id < lights.size(); ++id)
  {
    if (m_filter.passes(lightGroup.nameOf(id)))
    {
      lightIds.push_back(id);
    }
  }
  if (renderGroup(lightGroup, lightIds, resources, selection,
                  lights.size() < MAX_LIGHTS))
  {
    addLight(resources);
    selection.select({.type = Type::ePunctualLight,
                      .index = static_cast<uint32_t>(lights.size() - 1)});
  }

  // --- Instances ---
  const auto materialNames = namesById(resources.materialMap());
  const auto instanceNames = namesById(resources.instanceMap());
  const Group instanceGroup{
      .type = Type::eInstance,
      .name = "Instances",
      .nameOf = [&instanceNames](uint32_t id)
      { return nameOrId(instanceNames, id); },
      .detailOf =
          [&](uint32_t id)
      {
        return Detail{.text =
                          nameOrId(materialNames,
                                   resources.getInstances()[id].materialIndex)};
      }};
  if (renderGroup(instanceGroup, search(instanceNames), resources, selection))
  {
    ImGui::OpenPopup("Mesh");
  }
  if (ImGui::BeginPopup("Mesh"))
  {
    const auto& meshes = resources.meshMap();
    ImGui::TextDisabled(meshes.empty() ? "Add a mesh first" : "Mesh");
    std::optional<MeshID> mesh;
    if (nameItems(std::map(meshes.begin(), meshes.end()), mesh))
    {
      selection.select(
          {.type = Type::eInstance, .index = resources.createInstance(*mesh)});
    }
    ImGui::EndPopup();
  }

  // --- Materials ---
  const auto& materials = resources.getMaterials();
  std::vector<size_t> users(materials.size());
  for (const shaderio::Instance& instance : resources.getInstances())
  {
    if (instance.materialIndex < users.size())
    {
      ++users[instance.materialIndex];
    }
  }
  const Group materialGroup{
      .type = Type::eMaterial,
      .name = "Materials",
      .nameOf = [&materialNames](uint32_t id)
      { return nameOrId(materialNames, id); },
      .detailOf =
          [&](uint32_t id)
      {
        const glm::vec4& color = materials[id].baseColorFactor;
        return Detail{.text = users[id] == 0
                                  ? "unused"
                                  : fmt::format("{} used", users[id]),
                      .color = ImVec4(color.x, color.y, color.z, 1.0f)};
      }};
  if (renderGroup(materialGroup, search(materialNames), resources, selection))
  {
    shaderio::Material material{};
    material.baseColorFactor = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f);
    material.metallicFactor = 0.0f;
    material.roughnessFactor = 0.5f;
    material.ior = glm::vec3(1.5f);  // Standard glass/plastic IOR
    material.sigma_t = glm::vec3(0.0f);
    material.baseColorTextureIndex = -1;
    selection.select({.type = Type::eMaterial,
                      .index = resources.createMaterial(std::move(material))});
  }

  // --- Meshes ---
  const auto meshNames = namesById(resources.meshMap());
  const Group meshGroup{.type = Type::eMesh,
                        .name = "Meshes",
                        .nameOf = [&meshNames](uint32_t id)
                        { return nameOrId(meshNames, id); },
                        .detailOf = noDetail};
  if (renderGroup(meshGroup, search(meshNames), resources, selection))
  {
    addMesh();
  }

  // --- Textures ---
  const auto textureNames = namesById(resources.textureMap());
  std::vector<uint32_t> textureIds;
  for (const auto& [name, image] : resources.textureImageMap())
  {
    const auto id = static_cast<TextureID>(image.textureId);
    if (image.isValid() && id < textureNames.size() && textureNames[id] &&
        (m_filter.passes(*textureNames[id]) || m_filter.passes(image.filename)))
    {
      textureIds.push_back(id);
    }
  }
  std::ranges::sort(textureIds);
  const Group textureGroup{.type = Type::eTexture,
                           .name = "Textures",
                           .nameOf = [&textureNames](uint32_t id)
                           { return nameOrId(textureNames, id); },
                           .detailOf = noDetail};
  if (renderGroup(textureGroup, textureIds, resources, selection))
  {
    addTexture();
  }
  ImGui::End();
}

/**********************************************************/
bool SceneList::renderGroup(const Group& group,
                            const std::vector<uint32_t>& ids,
                            scene::SceneResourcesManager& resources,
                            SelectionEditor& selection, bool canAdd)
/**********************************************************/
{
  const ImGuiStyle& style = ImGui::GetStyle();
  // The part after ### keeps it open if the count changes
  const std::string label =
      fmt::format("{} {} ({})###{}", selectionIcon(group.type), group.name,
                  ids.size(), group.name);
  const bool open =
      ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_AllowOverlap);
  ImGui::PushID(group.name);
  ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize("+").x -
                  style.FramePadding.x * 2.0f);
  ImGui::BeginDisabled(!canAdd);
  const bool add = ImGui::SmallButton("+");
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("Add");

  if (open && !ids.empty())
  {
    // A long list scrolls on its own, so that the other groups stay in reach
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
    const float maxHeight =
        std::max(8.0f * rowHeight, ImGui::GetWindowHeight() * 0.35f);
    const float height = static_cast<float>(ids.size()) * rowHeight;
    if (ImGui::BeginChild("Rows", ImVec2(0.0f, std::min(height, maxHeight))))
    {
      ImGuiListClipper clipper;
      clipper.Begin(static_cast<int>(ids.size()), rowHeight);
      while (clipper.Step())
      {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
        {
          renderRow(group, ids, static_cast<size_t>(row), resources, selection);
        }
      }
    }
    ImGui::EndChild();
  }
  ImGui::PopID();
  return add;
}

/**********************************************************/
void SceneList::renderRow(const Group& group, const std::vector<uint32_t>& ids,
                          size_t row, scene::SceneResourcesManager& resources,
                          SelectionEditor& selection)
/**********************************************************/
{
  using Type = Selection::Type;
  const uint32_t id = ids[row];
  const Selection item{.type = group.type, .index = id};
  const std::string name = group.nameOf(id);

  ImGui::PushID(static_cast<int>(id));
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float right = start.x + ImGui::GetContentRegionAvail().x;
  const bool selected = selection.isSelected(item);
  if (ImGui::Selectable("##row", selected))
  {
    if (group.type == Type::eInstance)
    {
      clickInstance(ids, row, selection);
    }
    else
    {
      selection.select(item);
    }
  }
  if (group.type == Type::eMaterial && ImGui::BeginDragDropSource())
  {
    ImGui::SetDragDropPayload(kMaterialPayload, &id, sizeof(id));
    ImGui::TextUnformatted(name.c_str());
    ImGui::EndDragDropSource();
  }
  if (group.type == Type::eInstance)
  {
    if (const auto material = materialDropTarget())
    {
      selection.assignMaterial(resources, id, *material);
    }
  }
  ImGui::PopID();

  // --- Text over the selectable ---
  const Detail detail = group.detailOf(id);
  const float size = ImGui::GetTextLineHeight();
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  const float indent = ImGui::GetStyle().IndentSpacing;
  ImDrawList* drawList = ImGui::GetWindowDrawList();
  // The name keeps at least half of the row
  const float detailWidth = std::min(ImGui::CalcTextSize(detail.text.c_str()).x,
                                     (right - start.x) * 0.5f);
  float detailStart = right - detailWidth - gap;
  const auto text = [&](float from, float to, const std::string& value)
  {
    const float bottom = start.y + ImGui::GetTextLineHeightWithSpacing();
    ImGui::RenderTextEllipsis(drawList, ImVec2(from, start.y),
                              ImVec2(to, bottom), to, value.c_str(),
                              value.c_str() + value.size(), nullptr);
  };
  ImGui::PushStyleColor(ImGuiCol_Text,
                        ImGui::GetStyleColorVec4(
                            selected ? ImGuiCol_Text : ImGuiCol_TextDisabled));
  text(detailStart, right - gap + 1.0f, detail.text);
  ImGui::PopStyleColor();
  if (detail.color)
  {
    detailStart -= size + gap;
    drawList->AddRectFilled(ImVec2(detailStart, start.y + 2.0f),
                            ImVec2(detailStart + size - 2.0f, start.y + size),
                            ImGui::ColorConvertFloat4ToU32(*detail.color),
                            2.0f);
  }
  text(start.x + indent, detailStart - gap, name);
}

/**********************************************************/
void SceneList::clickInstance(const std::vector<InstanceID>& shown, size_t row,
                              SelectionEditor& selection)
/**********************************************************/
{
  const InstanceID id = shown[row];
  if (ImGui::GetIO().KeyShift)
  {
    // The last click may have been in the viewport
    const bool known = selection.isSelected(
        {.type = Selection::Type::eInstance, .index = m_rangeStart});
    const auto start = std::ranges::find(
        shown, known ? m_rangeStart : selection.current().index);
    if (!selection.instances().empty() && start != shown.end())
    {
      const auto [first, last] = std::minmax(start, shown.begin() + row);
      m_rangeStart = *start;
      selection.selectInstances({first, last + 1});
      return;
    }
  }
  m_rangeStart = id;
  if (ImGui::GetIO().KeyCtrl)
  {
    selection.toggleInstance(id);
  }
  else
  {
    selection.select({.type = Selection::Type::eInstance, .index = id});
  }
}

}  // namespace app
