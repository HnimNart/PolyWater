#include "meshes_editor.hpp"

#include <fmt/format.h>

#include "property_editor.hpp"
#include "shaders/shared/structs.h"

namespace app
{

/**********************************************************/
void meshFields(const shaderio::MeshPrimitive& mesh)
/**********************************************************/
{
  namespace PE = app;
  const shaderio::BoundingBox& bbox = mesh.bbox;
  PE::Text("Vertices", fmt::format("{}", mesh.triMesh.positions.count).c_str());
  PE::Text("Indices", fmt::format("{}", mesh.triMesh.indices.count).c_str());
  PE::Text("BBox Min", fmt::format("{:.1f}, {:.1f}, {:.1f}", bbox.min.x,
                                   bbox.min.y, bbox.min.z)
                           .c_str());
  PE::Text("BBox Max", fmt::format("{:.1f}, {:.1f}, {:.1f}", bbox.max.x,
                                   bbox.max.y, bbox.max.z)
                           .c_str());
}

}  // namespace app
