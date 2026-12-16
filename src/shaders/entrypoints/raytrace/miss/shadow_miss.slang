#include "entrypoints/raytrace/ray_common.h.slang"

/**********************************************************/
[shader("miss")] void shadow_miss(inout ShadowPayload payload)
/**********************************************************/
{
  payload.isHit = false;
}
