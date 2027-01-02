/*
 * Copyright (c) 2025, NVIDIA CORPORATION.  All rights reserved.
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
 * SPDX-FileCopyrightText: Copyright (c) 2025, NVIDIA CORPORATION.
 * SPDX-License-Identifier: Apache-2.0
 */

#include "window.hpp"

#include <algorithm>
#include <cmath>

namespace app
{

/**********************************************************/
bool isWindowHovered(ImGuiWindow* refWindow)
/**********************************************************/
{
  if (!refWindow)
    return false;
  ImGuiContext& g = *ImGui::GetCurrentContext();
  if (g.HoveredWindow != refWindow)
    return false;
  if (!ImGui::IsWindowContentHoverable(refWindow, ImGuiFocusedFlags_RootWindow))
    return false;
  if (g.ActiveId != 0 && !g.ActiveIdAllowOverlap &&
      g.ActiveId != refWindow->MoveId)
    return false;

  // Cancel if over the title bar
  {
    if (g.IO.ConfigWindowsMoveFromTitleBarOnly)
      if (!(refWindow->Flags & ImGuiWindowFlags_NoTitleBar) ||
          refWindow->DockIsActive)
        if (refWindow->TitleBarRect().Contains(g.IO.MousePos))
          return false;
  }

  return true;
}

/**********************************************************/
ImRect viewportImageRect(const ImGuiWindow& viewport, float aspectRatio)
/**********************************************************/
{
  const ImVec2 origin = viewport.ContentRegionRect.Min;
  const ImVec2 content = viewport.ContentRegionRect.GetSize();
  const float maxWidth = std::max(content.x, 1.0f);
  const float maxHeight = std::max(content.y, 1.0f);
  const float width = std::min(maxWidth, std::round(maxHeight * aspectRatio));
  const float height = std::min(maxHeight, std::round(maxWidth / aspectRatio));
  const ImVec2 min(origin.x + std::floor((maxWidth - width) * 0.5f),
                   origin.y + std::floor((maxHeight - height) * 0.5f));
  return {min, ImVec2(min.x + width, min.y + height)};
}
}  // namespace app