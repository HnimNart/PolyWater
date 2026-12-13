#pragma once

#include "slang_types.h"

#ifdef __cplusplus
#include <cstddef>
#endif

NAMESPACE_SHADERIO_BEGIN()
struct LightmapPreviewPush
{
  float4x4 mvp;
  DevicePtr<uint8_t> buffer;
  uint32_t positionOffset;
  uint32_t positionStride;
  uint32_t uvOffset;
  uint32_t uvStride;
  uint32_t atlasWidth;
  uint32_t atlasHeight;
  float4 color;
};
#ifdef __cplusplus
static_assert(offsetof(LightmapPreviewPush, color) == 96);
static_assert(sizeof(LightmapPreviewPush) == 112);
#endif
NAMESPACE_SHADERIO_END()
