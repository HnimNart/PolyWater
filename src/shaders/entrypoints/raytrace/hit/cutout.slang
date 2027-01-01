#include "entrypoints/raytrace/ray_common.h.slang"
#include "include/core/cutout.h.slang"

// Lets rays pass through the holes of cutout materials. Opaque instances never
// run it.
/**********************************************************/
[shader("anyhit")] void
rahit_cutout(inout HitPayload payload,
             in BuiltInTriangleIntersectionAttributes attr)
/**********************************************************/
{
  HitState state = getHitState();
  HitGeometry hit = getHitGeometry(state, attr, uint(FETCH::UV));
  if (isCutOut(state.material, hit.uv))
    IgnoreHit();
}
