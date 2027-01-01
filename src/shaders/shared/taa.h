#pragma once

#include "slang_types.h"

NAMESPACE_SHADERIO_BEGIN()

// Bindings of taa.slang
enum BindTaa
{
  eTaaInColor = 0,
  eTaaInDepth,
  eTaaInHistory,
  eTaaOutColor,
  eTaaBindingCount
};

struct TaaPush
{
  float4x4 reprojection;  // From clip space of this frame to the previous one,
                          // both without jitter
  float2 jitter;          // Of this frame, in normalized device coordinates
  int historyValid;
};

NAMESPACE_SHADERIO_END()
