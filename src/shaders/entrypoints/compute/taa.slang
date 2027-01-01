#include "shared/taa.h"

// clang-format off
[[vk::binding(BindTaa::eTaaInColor, 0)]]   Texture2D<float4> inColor;
[[vk::binding(BindTaa::eTaaInDepth, 0)]]   Texture2D<float> inDepth;
[[vk::binding(BindTaa::eTaaInHistory, 0)]] Sampler2D<float4> inHistory;
[[vk::binding(BindTaa::eTaaOutColor, 0)]]  RWTexture2D<float4> outColor;
// clang-format on

[[vk::push_constant]]
ConstantBuffer<TaaPush> pc;

[[vk::constant_id(0)]] const uint kWorkgroupSize = 16;

static const float BLEND_WEIGHT = 0.1f;  // Of the new frame
static const float MAX_HALF = 65504.0f;

// Brightness, and two color differences. Compressing the brightness to [0, 1)
// keeps single bright samples from flickering.
/**********************************************************/
float3 toCompressedYCoCg(float3 color)
/**********************************************************/
{
  color = clamp(color, float3(0.0f), float3(MAX_HALF));
  float3 result = float3(dot(color, float3(0.25f, 0.5f, 0.25f)),
                         dot(color, float3(0.5f, 0.0f, -0.5f)),
                         dot(color, float3(-0.25f, 0.5f, -0.25f)));
  return result / (1.0f + result.x);
}

/**********************************************************/
float3 fromCompressedYCoCg(float3 color)
/**********************************************************/
{
  color /= max(1.0f - color.x, 1.0f / MAX_HALF);
  float3 result = float3(color.x + color.y - color.z, color.x + color.z,
                         color.x - color.y - color.z);
  return clamp(result, float3(0.0f), float3(MAX_HALF));
}

// Catmull-Rom filter without its corners, which hardly count. Linear filtering
// would blur the image a bit more in every frame that the camera moves.
/**********************************************************/
float3 sampleHistory(float2 uv, float2 size)
/**********************************************************/
{
  float2 position = uv * size;
  float2 center = floor(position - 0.5f) + 0.5f;
  float2 f = position - center;

  float2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f));
  float2 w1 = 1.0f + f * f * (-2.5f + 1.5f * f);
  float2 w2 = f * (0.5f + f * (2.0f - 1.5f * f));
  float2 w3 = f * f * (-0.5f + 0.5f * f);
  float2 w12 = w1 + w2;

  // The sampler repeats the image, so stay half a texel away from the border
  float2 low = 0.5f / size;
  float2 high = 1.0f - low;
  float2 uv0 = clamp((center - 1.0f) / size, low, high);
  float2 uv12 = clamp((center + w2 / w12) / size, low, high);
  float2 uv3 = clamp((center + 2.0f) / size, low, high);

  float4 sum =
      float4(inHistory.SampleLevel(float2(uv12.x, uv0.y), 0).rgb, 1.0f) *
      (w12.x * w0.y);
  sum += float4(inHistory.SampleLevel(float2(uv0.x, uv12.y), 0).rgb, 1.0f) *
         (w0.x * w12.y);
  sum += float4(inHistory.SampleLevel(uv12, 0).rgb, 1.0f) * (w12.x * w12.y);
  sum += float4(inHistory.SampleLevel(float2(uv3.x, uv12.y), 0).rgb, 1.0f) *
         (w3.x * w12.y);
  sum += float4(inHistory.SampleLevel(float2(uv12.x, uv3.y), 0).rgb, 1.0f) *
         (w12.x * w3.y);
  return sum.rgb / sum.a;
}

/**********************************************************/
[shader("compute")]
[numthreads(kWorkgroupSize, kWorkgroupSize, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
/**********************************************************/
{
  int2 pixel = int2(dispatchThreadID.xy);
  uint width, height;
  inColor.GetDimensions(width, height);
  int2 size = int2(width, height);
  if (any(pixel >= size))
    return;

  float4 color = inColor[pixel];
  outColor[pixel] = color;
  if (pc.historyValid == 0)
    return;

  // The range of colors around the pixel, and the closest surface. Moving along
  // with that surface keeps the edges of objects smooth.
  float3 lowest = float3(MAX_HALF);
  float3 highest = float3(-MAX_HALF);
  int2 closest = pixel;
  float closestDepth = inDepth[pixel];
  for (int y = -1; y <= 1; ++y)
  {
    for (int x = -1; x <= 1; ++x)
    {
      int2 coord = clamp(pixel + int2(x, y), int2(0, 0), size - 1);
      float3 neighbor = toCompressedYCoCg(inColor[coord].rgb);
      lowest = min(lowest, neighbor);
      highest = max(highest, neighbor);

      float depth = inDepth[coord];
      if (depth < closestDepth)
      {
        closestDepth = depth;
        closest = coord;
      }
    }
  }

  // Where the surface was in the previous frame
  float2 ndc =
      (float2(closest) + 0.5f) / float2(size) * 2.0f - 1.0f - pc.jitter;
  float4 previous = mul(float4(ndc, closestDepth, 1.0f), pc.reprojection);
  float2 motion = (previous.xy / previous.w - ndc) * 0.5f;
  float2 uv = (float2(pixel) + 0.5f) / float2(size) + motion;
  if (previous.w <= 0.0f || any(uv < 0.0f) || any(uv > 1.0f))
    return;  // It was not in view

  // Old colors out of the range belong to something that is no longer there
  float3 history = toCompressedYCoCg(sampleHistory(uv, float2(size)));
  history = clamp(history, lowest, highest);
  float3 current = toCompressedYCoCg(color.rgb);
  color.rgb = fromCompressedYCoCg(lerp(history, current, BLEND_WEIGHT));
  outColor[pixel] = color;
}
