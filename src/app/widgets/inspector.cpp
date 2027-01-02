#include "inspector.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "asset_widgets.hpp"
#include "camera.hpp"
#include "fonts.hpp"
#include "instance_editor.hpp"
#include "material_editor.hpp"
#include "meshes_editor.hpp"
#include "property_editor.hpp"
#include "scene_info.hpp"
#include "texture_editor.hpp"

namespace
{

/**********************************************************/
std::string selectionName(const scene::SceneResourcesManager& resources,
                          const app::SelectionEditor& selection)
/**********************************************************/
{
  using Type = app::Selection::Type;
  const app::Selection& current = selection.current();
  const std::string* name = nullptr;
  switch (current.type)
  {
    case Type::eInstance:
      if (selection.instances().size() > 1)
      {
        return fmt::format("{} instances", selection.instances().size());
      }
      name = app::findName(resources.instanceMap(), current.index);
      break;
    case Type::eMaterial:
      name = app::findName(resources.materialMap(), current.index);
      break;
    case Type::eMesh:
      name = app::findName(resources.meshMap(), current.index);
      break;
    case Type::eTexture:
      name = app::findName(resources.textureMap(), current.index);
      break;
    case Type::ePunctualLight:
      break;
    default:
      return app::selectionKind(current.type);
  }
  return name ? *name
              : fmt::format("{} {}", app::selectionKind(current.type),
                            current.index);
}

/**********************************************************/
void userList(const std::vector<uint32_t>& ids,
              const std::vector<const std::string*>& names,
              const std::function<void(uint32_t)>& onClick)
/**********************************************************/
{
  const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
  const float rows = static_cast<float>(std::min<size_t>(ids.size(), 8));
  if (ImGui::BeginChild("Users", ImVec2(0.0f, rows * rowHeight)))
  {
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(ids.size()), rowHeight);
    while (clipper.Step())
    {
      for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
      {
        const uint32_t id = ids[row];
        ImGui::PushID(row);
        if (ImGui::Selectable(id < names.size() && names[id]
                                  ? names[id]->c_str()
                                  : std::to_string(id).c_str()))
        {
          onClick(id);
        }
        ImGui::PopID();
      }
    }
  }
  ImGui::EndChild();
}

}  // namespace

namespace app
{

/**********************************************************/
bool Inspector::render(const Context& context, SelectionEditor& selection)
/**********************************************************/
{
  using Type = Selection::Type;
  const Selection current = selection.current();
  if (m_revision != selection.revision())
  {
    m_revision = selection.revision();
    m_field = {};
    const ImGuiWindow* window = ImGui::FindWindowByName("Inspector");
    if (current.type != Type::eNone && window && window->DockNode &&
        window->DockNode->TabBar)
    {
      // Comes to the front of its tabs, but does not take the keyboard
      window->DockNode->TabBar->NextSelectedTabId = window->TabId;
    }
  }

  bool cameraChanged = false;
  bool remove = false;
  std::optional<Selection> next;  // Applied last, to not change what is drawn
  const GoTo goTo = [&next](const Selection& target) { next = target; };
  if (ImGui::Begin("Inspector"))
  {
    renderHeader(context.resources, selection);
    // The header may have gone back or forward
    if (selection.current() == current)
    {
      switch (current.type)
      {
        case Type::eInstance:
          remove = renderInstances(context, selection, goTo);
          break;
        case Type::ePunctualLight:
          remove = renderLight(context, selection);
          break;
        case Type::eMaterial:
          renderInstanceList(context, &shaderio::Instance::materialIndex,
                             current.index, selection, goTo);
          renderMaterial(context, current.index, goTo);
          break;
        case Type::eMesh:
          remove = renderMesh(context, current.index, selection, goTo);
          break;
        case Type::eTexture:
          remove = renderTexture(context, current.index, goTo);
          break;
        case Type::eSceneInfo:
          sceneInfoWidget(context.resources);
          break;
        case Type::eCamera:
          cameraChanged = cameraWidget(context.camera);
          break;
        case Type::eEnvironment:
          context.lightEditor.render(context.resources,
                                     context.deviceResources);
          break;
        case Type::eNone:
          ImGui::TextDisabled("Select something in the scene to edit it.");
          break;
      }
    }
  }
  ImGui::End();

  if (remove)
  {
    selection.removeSelected(context.resources);
  }
  else if (next)
  {
    selection.select(*next);
  }
  return cameraChanged;
}

/**********************************************************/
void Inspector::renderHeader(const scene::SceneResourcesManager& resources,
                             SelectionEditor& selection)
/**********************************************************/
{
  using Direction = SelectionEditor::Direction;
  const Selection current = selection.current();
  const std::string name = selectionName(resources, selection);
  const auto stepButton =
      [&](const char* icon, const char* tooltip, Direction direction)
  {
    ImGui::BeginDisabled(!selection.canStep(resources, direction));
    if (ImGui::Button(icon))
    {
      selection.step(resources, direction);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", tooltip);
    ImGui::SameLine();
  };
  stepButton(ICON_MS_ARROW_BACK, "Back to the last selection",
             Direction::eBack);
  stepButton(ICON_MS_ARROW_FORWARD, "Forward", Direction::eForward);

  if (current.type == Selection::Type::eNone)
  {
    ImGui::NewLine();
  }
  else
  {
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s %s", selectionIcon(current.type), name.c_str());
    if (selection.instances().size() <= 1 &&
        name != selectionKind(current.type))
    {
      ImGui::SameLine();
      ImGui::TextDisabled("%s", selectionKind(current.type));
    }
  }
  ImGui::Separator();
}

/**********************************************************/
bool Inspector::renderInstances(const Context& context,
                                SelectionEditor& selection, const GoTo& goTo)
/**********************************************************/
{
  scene::SceneResourcesManager& resources = context.resources;
  const std::vector<InstanceID>& ids = selection.instances();
  const bool single = ids.size() == 1;
  if (single)
  {
    selection.renderTools(resources);
    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen) &&
        app::begin("Transform"))
    {
      // Text that is typed in must not go to the next object
      ImGui::PushID(static_cast<int>(ids[0]));
      shaderio::Instance instance = resources.getInstances()[ids[0]];
      const auto& bbox = resources.getMeshFromIdx(instance.meshIndex).bbox;
      if (transformFields(instance, bbox, m_field))
      {
        resources.setInstance(ids[0], instance);
      }
      ImGui::PopID();
      app::end();
    }
  }

  if (ImGui::CollapsingHeader("Connections", ImGuiTreeNodeFlags_DefaultOpen) &&
      app::begin("Connections"))
  {
    connectionFields(resources, ids, context.shaderRegistry, goTo);
    app::end();
  }

  if (single)
  {
    const MaterialID id = resources.getInstances()[ids[0]].materialIndex;
    const std::string* name = findName(resources.materialMap(), id);
    // The part after ### keeps it open if the name changes
    const std::string label = fmt::format("Material: {}###Material",
                                          name ? *name : std::to_string(id));
    if (ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
    {
      const auto users = std::ranges::count(resources.getInstances(), id,
                                            &shaderio::Instance::materialIndex);
      if (users > 1)
      {
        ImGui::TextDisabled("Shared by %td instances", users);
      }
      renderMaterial(context, id, goTo);
    }
  }
  return deleteButton(
      single ? "Delete Instance"
             : fmt::format("Delete {} Instances", ids.size()).c_str());
}

/**********************************************************/
bool Inspector::renderLight(const Context& context, SelectionEditor& selection)
/**********************************************************/
{
  const uint32_t index = selection.current().index;
  shaderio::PunctualLight light = context.resources.getPunctualLights()[index];
  selection.renderTools(context.resources);
  if (app::begin("Light"))
  {
    ImGui::PushID(static_cast<int>(index));
    if (lightFields(light, m_field))
    {
      context.resources.setPunctualLight(index, light);
    }
    ImGui::PopID();
    app::end();
  }
  return deleteButton("Delete Light");
}

/**********************************************************/
void Inspector::renderMaterial(const Context& context, MaterialID id,
                               const GoTo& goTo)
/**********************************************************/
{
  if (id >= context.resources.getMaterials().size() || !app::begin("Material"))
  {
    return;
  }
  ImGui::PushID(static_cast<int>(id));
  shaderio::Material material = context.resources.getMaterials()[id];
  const auto goToTexture = [&goTo](TextureID texture)
  { goTo({.type = Selection::Type::eTexture, .index = texture}); };
  if (materialFields(material, context.resources, goToTexture))
  {
    context.resources.setMaterial(id, material);
  }
  ImGui::PopID();
  app::end();
}

/**********************************************************/
bool Inspector::renderMesh(const Context& context, MeshID id,
                           SelectionEditor& selection, const GoTo& goTo)
/**********************************************************/
{
  scene::SceneResourcesManager& resources = context.resources;
  renderInstanceList(context, &shaderio::Instance::meshIndex, id, selection,
                     goTo);
  if (app::begin("Mesh"))
  {
    app::Text("Mesh ID", "%u", id);
    meshFields(resources.getMeshes()[id]);
    app::end();
  }
  if (ImGui::Button("Add Instance"))
  {
    goTo({.type = Selection::Type::eInstance,
          .index = resources.createInstance(id)});
  }
  ImGui::SameLine();
  return deleteMeshButton(resources, id);
}

/**********************************************************/
bool Inspector::renderTexture(const Context& context, TextureID id,
                              const GoTo& goTo)
/**********************************************************/
{
  const scene::SceneResourcesManager& resources = context.resources;
  const auto& materials = resources.getMaterials();
  std::vector<MaterialID> users;
  for (MaterialID i = 0; i < materials.size(); ++i)
  {
    const shaderio::Material& material = materials[i];
    const int texture = static_cast<int>(id);
    if (material.baseColorTextureIndex == texture ||
        material.normalTextureIndex == texture ||
        material.metallicRoughnessTextureIndex == texture)
    {
      users.push_back(i);
    }
  }
  const std::string label =
      fmt::format("Used by {} material{}###Users", users.size(),
                  users.size() == 1 ? "" : "s");
  if (ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen) &&
      !users.empty())
  {
    userList(
        users, namesById(resources.materialMap()), [&goTo](MaterialID material)
        { goTo({.type = Selection::Type::eMaterial, .index = material}); });
  }

  const auto& images = resources.textureImageMap();
  const auto image = std::ranges::find_if(
      images, [id](const auto& item)
      { return static_cast<TextureID>(item.second.textureId) == id; });
  return image != images.end() &&
         textureWidget(resources, image->second, *context.deviceResources);
}

/**********************************************************/
void Inspector::renderInstanceList(const Context& context,
                                   uint32_t shaderio::Instance::* member,
                                   uint32_t id, SelectionEditor& selection,
                                   const GoTo& goTo)
/**********************************************************/
{
  const auto& instances = context.resources.getInstances();
  std::vector<InstanceID> users;
  for (InstanceID i = 0; i < instances.size(); ++i)
  {
    if (instances[i].*member == id)
    {
      users.push_back(i);
    }
  }
  const std::string label =
      fmt::format("Used by {} instance{}###Users", users.size(),
                  users.size() == 1 ? "" : "s");
  if (!ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen) ||
      users.empty())
  {
    return;
  }
  const bool selectAll = ImGui::Button("Select all");
  userList(users, namesById(context.resources.instanceMap()),
           [&goTo](InstanceID instance)
           { goTo({.type = Selection::Type::eInstance, .index = instance}); });
  if (selectAll)
  {
    selection.selectInstances(std::move(users));
  }
}

}  // namespace app
