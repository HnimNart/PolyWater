#include "include/core/bilateral.h.slang"
#include "include/light/split_lighting.h.slang"
#include "shared/shadow_denoise.h"

// clang-format off
[[vk::binding(BindShadowDenoise::eInSharp, 0)]]        Texture2D<float4> inSharp;
[[vk::binding(BindShadowDenoise::eInNormal, 0)]]       Texture2D<float4> inNormal;
[[vk::binding(BindShadowDenoise::eInAlbedo, 0)]]       Texture2D<float4> inAlbedo;
[[vk::binding(BindShadowDenoise::eInDepth, 0)]]        Texture2D<float> inDepth;
[[vk::binding(BindShadowDenoise::eInUnshadowed, 0)]]   Texture2D<float4> inUnshadowed;
[[vk::binding(BindShadowDenoise::eInShadowRatio, 0)]]  Texture2D<float4> inShadowRatio;
[[vk::binding(BindShadowDenoise::eInSkyLight, 0)]]     Texture2D<float4> inSkyLight;
[[vk::binding(BindShadowDenoise::eOutShadowRatio, 0)]] RWTexture2D<float4> outShadowRatio;
[[vk::binding(BindShadowDenoise::eOutSkyLight, 0)]]    RWTexture2D<float4> outSkyLight;
[[vk::binding(BindShadowDenoise::eOutColor, 0)]]       RWTexture2D<float4> outColor;
// clang-format on

[[vk::push_constant]]
ConstantBuffer<ShadowDenoisePush> pc;

static const int MAX_RADIUS = 16;

// Where the blur stops at edges. These hardly change the image, so they are not
// settings.
static const float NORMAL_POWER = 16.0f;  // Higher stops at flatter creases
static const float DEPTH_SCALE = 3.0f;    // Higher allows larger depth steps

// Blurs along one axis. A horizontal and a vertical pass together cover a
// square with far fewer samples than a square kernel.
/**********************************************************/
void blurLighting(int2 pixel, int2 size, float3 centerNormal,
                  inout float4 ratio, inout float4 skyLight)
/**********************************************************/
{
  BilateralKernel kernel =
      BilateralKernel(pixel, size, pc.sampleSpacing, centerNormal, inDepth,
                      pc.spatialSigma, NORMAL_POWER, DEPTH_SCALE);

  float3 sumRatio = float3(0.0f);
  float3 sumRatioWeight = float3(0.0f);
  float3 sumSky = float3(0.0f);
  float sumSkyWeight = 0.0f;

  int2 axis = pc.step == ShadowDenoiseStep::eBlurHorizontal ? int2(1, 0)
                                                            : int2(0, 1);
  int radius = clamp(int(ceil(2.0f * pc.spatialSigma)), 1, MAX_RADIUS);
  for (int i = -radius; i <= radius; ++i)
  {
    int2 tap = axis * i;
    int2 coord = kernel.sampleCoord(tap);
    float weight = kernel.weight(tap, inNormal[coord].xyz, inDepth[coord]);
    if (weight <= 0.0f)
      continue;

    // The ratio means nothing in channels that no lamp reaches
    float3 ratioWeight = select(inUnshadowed[coord].rgb > float3(0.0f),
                                float3(weight), float3(0.0f));
    sumRatio += inShadowRatio[coord].rgb * ratioWeight;
    sumRatioWeight += ratioWeight;

    // Alpha is 0 where the surface receives no sky light (emissives)
    float4 sampleSky = inSkyLight[coord];
    float skyWeight = sampleSky.a > 0.0f ? weight : 0.0f;
    sumSky += sampleSky.rgb * skyWeight;
    sumSkyWeight += skyWeight;
  }

  ratio.rgb = select(sumRatioWeight > float3(1e-6f),
                     sumRatio / max(sumRatioWeight, float3(1e-6f)), ratio.rgb);
  if (skyLight.a > 0.0f && sumSkyWeight > 1e-6f)
    skyLight.rgb = sumSky / sumSkyWeight;
}

/**********************************************************/
[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
/**********************************************************/
{
  int2 pixel = int2(dispatchThreadID.xy);

  uint width, height;
  inSharp.GetDimensions(width, height);

  if (pixel.x >= width || pixel.y >= height)
    return;

  float3 normal = inNormal[pixel].xyz;
  float4 ratio = inShadowRatio[pixel];
  float4 skyLight = inSkyLight[pixel];

  // Sky / background pixels have zero normal; pass through unblurred
  bool isBackground = dot(normal, normal) < 0.01f;
  if (pc.step != ShadowDenoiseStep::eCombine && !isBackground)
    blurLighting(pixel, int2(width, height), normal, ratio, skyLight);

  bool combines = pc.step == ShadowDenoiseStep::eCombine ||
                  pc.step == ShadowDenoiseStep::eBlurVerticalAndCombine;
  if (!combines || pc.showBuffers != 0)
  {
    outShadowRatio[pixel] = ratio;
    outSkyLight[pixel] = skyLight;
  }
  if (!combines)
    return;

  float4 color = inSharp[pixel];
  if (!isBackground)
  {
    SplitLightingTexels texels;
    texels.sharp = color;
    texels.unshadowed = inUnshadowed[pixel];
    texels.shadowRatio = ratio;
    texels.skyLight = skyLight;
    color.rgb = combineSplitLighting(texels, inAlbedo[pixel].rgb);
  }
  outColor[pixel] = color;
}
