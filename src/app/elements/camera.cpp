/*
 * Copyright (c) 2023-2025, NVIDIA CORPORATION.  All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * SPDX-FileCopyrightText: Copyright (c) 2023-2025, NVIDIA CORPORATION.
 * SPDX-License-Identifier: Apache-2.0
 */

#include "camera.hpp"

#include <app/widgets/transform_gizmo.hpp>
#include <app/widgets/window.hpp>
#include <core/logger.hpp>

/**********************************************************/
void app::ElementCamera::updateCamera(
    std::shared_ptr<core::CameraManipulator> cameraManip,
    ImGuiWindow* viewportWindow)
/**********************************************************/
{
  core::CameraManipulator::Inputs inputs;  // Mouse and keyboard inputs

  cameraManip->updateAnim();  // This makes the camera to transition smoothly to
                              // the new position

  // Check if the mouse cursor is over the "Viewport", check for all inputs that
  // can manipulate the camera.
  if (!app::isWindowHovered(viewportWindow))
    return;

  // The mouse is moving an object, not the camera
  if (app::TransformGizmo::isDragging())
  {
    return;
  }

  // The left button also selects, so it only moves the camera once it is too
  // far for a click. SelectionPickerElement uses the same distance.
  inputs.lmb = ImGui::IsMouseDragging(ImGuiMouseButton_Left);
  inputs.rmb = ImGui::IsMouseDown(ImGuiMouseButton_Right);
  inputs.mmb = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
  inputs.ctrl = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) ||
                ImGui::IsKeyDown(ImGuiKey_RightCtrl);
  inputs.shift = ImGui::IsKeyDown(ImGuiKey_LeftShift) ||
                 ImGui::IsKeyDown(ImGuiKey_RightShift);
  inputs.alt =
      ImGui::IsKeyDown(ImGuiKey_LeftAlt) || ImGui::IsKeyDown(ImGuiKey_RightAlt);

  // None of the modifiers should be pressed for the single key: WASD and arrows
  if (!inputs.alt)
  {
    // Speed of the camera movement when using WASD and arrows
    float keyMotionFactor = ImGui::GetIO().DeltaTime;
    if (inputs.shift)
    {
      keyMotionFactor *= 5.0F;  // Speed up the camera movement
    }
    if (inputs.ctrl)
    {
      keyMotionFactor *= 0.1F;  // Slow down the camera movement
    }

    if (ImGui::IsKeyDown(ImGuiKey_W))
    {
      cameraManip->keyMotion({keyMotionFactor, 0},
                             core::CameraManipulator::Dolly);
      inputs.shift = inputs.ctrl = false;
    }

    if (ImGui::IsKeyDown(ImGuiKey_S))
    {
      cameraManip->keyMotion({-keyMotionFactor, 0},
                             core::CameraManipulator::Dolly);
      inputs.shift = inputs.ctrl = false;
    }

    if (ImGui::IsKeyDown(ImGuiKey_D) || ImGui::IsKeyDown(ImGuiKey_RightArrow))
    {
      cameraManip->keyMotion({keyMotionFactor, 0},
                             core::CameraManipulator::Pan);
      inputs.shift = inputs.ctrl = false;
    }

    if (ImGui::IsKeyDown(ImGuiKey_A) || ImGui::IsKeyDown(ImGuiKey_LeftArrow))
    {
      cameraManip->keyMotion({-keyMotionFactor, 0},
                             core::CameraManipulator::Pan);
      inputs.shift = inputs.ctrl = false;
    }

    if (ImGui::IsKeyDown(ImGuiKey_UpArrow))
    {
      cameraManip->keyMotion({0, keyMotionFactor},
                             core::CameraManipulator::Pan);
      inputs.shift = inputs.ctrl = false;
    }

    if (ImGui::IsKeyDown(ImGuiKey_DownArrow))
    {
      cameraManip->keyMotion({0, -keyMotionFactor},
                             core::CameraManipulator::Pan);
      inputs.shift = inputs.ctrl = false;
    }
  }

  if (inputs.lmb || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 1.0F) ||
      ImGui::IsMouseDragging(ImGuiMouseButton_Right, 1.0F))
  {
    // Only use the movement of this frame, so that the camera does not jump
    // when the drag starts or comes back to the viewport
    const ImVec2 mousePos = ImGui::GetMousePos();
    const ImVec2 mouseDelta = ImGui::GetIO().MouseDelta;
    // The camera counts in pixels of the image, which can be shown smaller or
    // larger than it is
    const ImRect image =
        app::viewportImageRect(*viewportWindow, cameraManip->getAspectRatio());
    const glm::vec2 scale = glm::vec2(cameraManip->getWindowSize()) /
                            glm::vec2(image.GetWidth(), image.GetHeight());
    const glm::vec2 current(mousePos.x, mousePos.y);
    const glm::vec2 delta(mouseDelta.x, mouseDelta.y);
    cameraManip->setMousePosition((current - delta) * scale);
    cameraManip->mouseMove(current * scale, inputs);
  }

  // Mouse Wheel
  if (ImGui::GetIO().MouseWheel != 0.0F)
  {
    cameraManip->wheel(ImGui::GetIO().MouseWheel, inputs);
  }
}
/**********************************************************/
void app::ElementCamera::onAttach(Application*)
/**********************************************************/
{
  LOGI("Adding Camera Element\n");
}

/**********************************************************/
void app::ElementCamera::onUIRender()
/**********************************************************/
{
  // assert(m_cameraManip && "Missing setCamera");
  if (m_cameraManip)
  {
    updateCamera(m_cameraManip, ImGui::FindWindowByName("Viewport"));
  }
}

/**********************************************************/
void app::ElementCamera::onResize(WindowSize size)
/**********************************************************/
{
  // assert(m_cameraManip && "Missing setCamera");
  if (m_cameraManip)
  {
    m_cameraManip->setWindowSize(size);
  }
}
