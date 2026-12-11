#include "shared/structs.h"

[[vk::binding(0, 0)]] Texture2D<float4> inColor;
[[vk::binding(1, 0)]] Texture2D<float4> inNormal;
[[vk::binding(2, 0)]] Texture2D<float4> inAlbedo;
[[vk::binding(3, 0)]] Texture2D<float> inDepth;
[[vk::binding(4, 0)]] RWTexture2D<float4> outColor;

struct ShadowDenoisePush
{
  int stepSize;
  int isFirstPass;
  int isLastPass;
  float spatialSigma;
  float normalPower;
  float depthScale;
};

[[vk::push_constant]]
ConstantBuffer<ShadowDenoisePush> pc;

/**********************************************************/
float3 safeDemodulate(float3 color, float3 albedo)
/**********************************************************/
{
  // Avoid dividing by near-zero albedo; emissives have albedo == color
  return color / max(albedo, float3(0.05f));
}

/**********************************************************/
[numthreads(16, 16, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
/**********************************************************/
{
  int2 pixelCoord = int2(dispatchThreadID.xy);

  uint width, height;
  inColor.GetDimensions(width, height);

  if (pixelCoord.x >= width || pixelCoord.y >= height)
    return;

  float4 centerRaw = inColor[pixelCoord];
  if (pc.stepSize <= 0)
  {
    outColor[pixelCoord] = centerRaw;
    return;
  }

  float3 centerNormal = inNormal[pixelCoord].xyz;
  float3 centerAlbedo = inAlbedo[pixelCoord].xyz;

  // Sky / background pixels have zero normal; pass through unblurred
  if (dot(centerNormal, centerNormal) < 0.01f)
  {
    outColor[pixelCoord] = centerRaw;
    return;
  }

  centerNormal = normalize(centerNormal);
  float centerDepth = inDepth[pixelCoord];

  // Estimate local depth slope so angled surfaces aren't rejected by depth test
  int2 pL = max(pixelCoord - int2(1, 0), int2(0, 0));
  int2 pR = min(pixelCoord + int2(1, 0), int2(width - 1, height - 1));
  int2 pD = max(pixelCoord - int2(0, 1), int2(0, 0));
  int2 pU = min(pixelCoord + int2(0, 1), int2(width - 1, height - 1));
  float dzdx = 0.5f * (inDepth[pR] - inDepth[pL]);
  float dzdy = 0.5f * (inDepth[pU] - inDepth[pD]);
  float baseSlope = max(abs(dzdx), abs(dzdy));

  float3 sumColor = float3(0.0f);
  float sumWeight = 0.0f;

  int loopRadius = (pc.isFirstPass != 0) ? 3 : 2;
  float invTwoSigma2 =
      1.0f / (2.0f * max(pc.spatialSigma * pc.spatialSigma, 0.01f));

  for (int y = -loopRadius; y <= loopRadius; ++y)
  {
    for (int x = -loopRadius; x <= loopRadius; ++x)
    {
      int2 offset = int2(x, y) * pc.stepSize;
      int2 sampleCoord = clamp(pixelCoord + offset, int2(0, 0),
                               int2(width - 1, height - 1));

      float3 sampleNormal = inNormal[sampleCoord].xyz;
      if (dot(sampleNormal, sampleNormal) < 0.01f)
        continue;
      sampleNormal = normalize(sampleNormal);

      float sampleDepth = inDepth[sampleCoord];
      float3 sampleColor = inColor[sampleCoord].rgb;
      if (pc.isFirstPass != 0)
      {
        sampleColor = safeDemodulate(sampleColor, inAlbedo[sampleCoord].xyz);
      }

      float wSpatial = exp(-float(x * x + y * y) * invTwoSigma2);
      float wNormal =
          pow(max(0.0f, dot(centerNormal, sampleNormal)), pc.normalPower);

      float expectedDepth =
          centerDepth + dzdx * float(offset.x) + dzdy * float(offset.y);
      float depthDiff = abs(sampleDepth - expectedDepth);
      float depthSigma =
          max(baseSlope * float(pc.stepSize) * pc.depthScale +
                  centerDepth * 0.015f,
              2e-4f);
      float wDepth = exp(-depthDiff / depthSigma);


      float weight = wSpatial * wNormal * wDepth;
      sumColor += sampleColor * weight;
      sumWeight += weight;
    }
  }

  float3 centerVal = (pc.isFirstPass != 0)
                         ? safeDemodulate(centerRaw.rgb, centerAlbedo)
                         : centerRaw.rgb;
  float3 result = (sumWeight > 1e-6f) ? (sumColor / sumWeight) : centerVal;

  if (pc.isLastPass != 0)
  {
    result *= max(centerAlbedo, float3(0.05f));
  }

  outColor[pixelCoord] = float4(result, centerRaw.a);
}
