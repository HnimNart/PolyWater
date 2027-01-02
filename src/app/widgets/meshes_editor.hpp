#pragma once

#include "scene/resources/scene_resources.hpp"

namespace app
{

// Read-only rows of one mesh. Call inside a property table.
void meshFields(const shaderio::MeshPrimitive& mesh);

}  // namespace app
