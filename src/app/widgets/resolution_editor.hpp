#pragma once

#include <optional>

#include <glm/vec2.hpp>

#include "core/types.hpp"

namespace app
{

class ResolutionEditor
{
public:
  /**
   * @brief Lets the user choose a preset or type a size for the image.
   * @param resolution Empty if the image follows the viewport window.
   * @param current Size of the image right now.
   * @return true if the resolution changed.
   */
  bool render(std::optional<WindowSize>& resolution, const WindowSize& current);

private:
  glm::ivec2 m_typed{};
  bool m_typing = false;
};

}  // namespace app
