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

static const int GROUP_SIZE = 16;
static const int MAX_RADIUS = 16;

// Where the blur stops at edges. These hardly change the image, so they are not
// settings.
static const float NORMAL_POWER = 16.0f;  // Higher stops at flatter creases
static const float DEPTH_SCALE = 3.0f;    // Higher allows larger depth steps

// What the blur needs to know about the surface in a pixel
struct SurfaceTexel
{
  float3 normal;
  float depth;
  float3 hasLight;  // 1 in channels that a lamp reaches, otherwise 0
};

// A SurfaceTexel in 12 bytes. The tile is slower with larger ones.
struct PackedSurface
{
  uint normalXY;         // Half floats
  uint normalZAndLight;  // Half float, then one bit per channel of hasLight
  float depth;

  __init(SurfaceTexel surface)
  {
    normalXY = f32tof16(surface.normal.x) | (f32tof16(surface.normal.y) << 16);
    uint3 light = uint3(surface.hasLight) << uint3(16, 17, 18);
    normalZAndLight = f32tof16(surface.normal.z) | light.x | light.y | light.z;
    depth = surface.depth;
  }

  SurfaceTexel unpack()
  {
    SurfaceTexel surface;
    surface.normal = float3(f16tof32(normalXY & 0xffffu),
                            f16tof32(normalXY >> 16),
                            f16tof32(normalZAndLight & 0xffffu));
    surface.depth = depth;
    surface.hasLight = float3((normalZAndLight >> uint3(16, 17, 18)) & 1u);
    return surface;
  }
};

// The surfaces that a work group blurs over: its own pixels, and up to
// MAX_RADIUS more on both sides along the blur axis.
static const int MAX_TILE_LENGTH = GROUP_SIZE + 2 * MAX_RADIUS;
groupshared PackedSurface tile[MAX_TILE_LENGTH * GROUP_SIZE];

/**********************************************************/
SurfaceTexel readSurface(int2 pixel)
/**********************************************************/
{
  SurfaceTexel surface;
  surface.normal = inNormal[pixel].xyz;
  surface.depth = inDepth[pixel];
  surface.hasLight = select(inUnshadowed[pixel].rgb > float3(0.0f),
                            float3(1.0f), float3(0.0f));
  return surface;
}

/**********************************************************/
int blurRadius()
/**********************************************************/
{
  return clamp(int(ceil(2.0f * pc.spatialSigma)), 1, MAX_RADIUS);
}

// Position in the tile, for a pixel relative to the first one of the group
/**********************************************************/
int tileIndex(int2 offset, int2 axis)
/**********************************************************/
{
  int along = dot(offset, axis) + blurRadius();
  int across = dot(offset, axis.yx);
  return along * GROUP_SIZE + across;
}

// Neighboring pixels blur over mostly the same surfaces, so the work group
// reads each of them only once. All its threads have to call this.
/**********************************************************/
void loadTile(int2 firstPixel, int2 size, int2 axis, uint threadIndex)
/**********************************************************/
{
  int radius = blurRadius();
  int count = (GROUP_SIZE + 2 * radius) * GROUP_SIZE;
  for (int i = int(threadIndex); i < count; i += GROUP_SIZE * GROUP_SIZE)
  {
    int2 offset =
        axis * (i / GROUP_SIZE - radius) + axis.yx * (i % GROUP_SIZE);
    int2 pixel = clamp(firstPixel + offset, int2(0, 0), size - 1);
    tile[i] = PackedSurface(readSurface(pixel));
  }
  GroupMemoryBarrierWithGroupSync();
}

// Blurs along one axis. A horizontal and a vertical pass together cover a
// square with far fewer samples than a square kernel.
/**********************************************************/
void blurLighting(int2 pixel, int2 size, int2 axis, bool useTile,
                  float3 centerNormal, inout float4 ratio,
                  inout float4 skyLight)
/**********************************************************/
{
  BilateralKernel kernel =
      BilateralKernel(pixel, size, pc.sampleSpacing, centerNormal, inDepth,
                      pc.spatialSigma, NORMAL_POWER, DEPTH_SCALE);

  float3 sumRatio = float3(0.0f);
  float3 sumRatioWeight = float3(0.0f);
  float3 sumSky = float3(0.0f);
  float sumSkyWeight = 0.0f;

  int radius = blurRadius();
  for (int i = -radius; i <= radius; ++i)
  {
    int2 tap = axis * i;
    int2 coord = kernel.sampleCoord(tap);
    SurfaceTexel surface;
    if (useTile)
      surface = tile[tileIndex(pixel % GROUP_SIZE + tap, axis)].unpack();
    else
      surface = readSurface(coord);
    float weight = kernel.weight(tap, surface.normal, surface.depth);
    if (weight <= 0.0f)
      continue;

    // The ratio means nothing in channels that no lamp reaches
    float3 ratioWeight = weight * surface.hasLight;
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
[numthreads(GROUP_SIZE, GROUP_SIZE, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID,
          uint3 groupID : SV_GroupID, uint threadIndex : SV_GroupIndex)
/**********************************************************/
{
  int2 pixel = int2(dispatchThreadID.xy);

  uint width, height;
  inSharp.GetDimensions(width, height);

  int2 size = int2(width, height);

  int2 axis = pc.step == ShadowDenoiseStep::eBlurHorizontal ? int2(1, 0)
                                                            : int2(0, 1);
  // With wider spacing the samples lie too far apart for a tile
  bool useTile =
      pc.step != ShadowDenoiseStep::eCombine && pc.sampleSpacing == 1;
  if (useTile)
    loadTile(int2(groupID.xy) * GROUP_SIZE, size, axis, threadIndex);

  if (any(pixel >= size))
    return;

  float3 normal = inNormal[pixel].xyz;
  float4 ratio = inShadowRatio[pixel];
  float4 skyLight = inSkyLight[pixel];

  // Sky / background pixels have zero normal; pass through unblurred
  bool isBackground = dot(normal, normal) < 0.01f;
  if (pc.step != ShadowDenoiseStep::eCombine && !isBackground)
    blurLighting(pixel, size, axis, useTile, normal, ratio, skyLight);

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
