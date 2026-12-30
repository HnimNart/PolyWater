#ifndef BILATERAL_H
#define BILATERAL_H 1

// Weights of a cross-bilateral blur that stops at edges in depth and normals.
struct BilateralKernel
{
  int2 center;
  int2 maxCoord;
  int spacing;
  float3 normal;
  float depth;
  float2 depthSlope;
  float depthSigma;
  float invTwoSigma2;
  float normalPower;

  __init(int2 pixel, int2 size, int sampleSpacing, float3 centerNormal,
         Texture2D<float> depthImage, float spatialSigma, float normalExponent,
         float depthScale)
  {
    center = pixel;
    maxCoord = size - 1;
    spacing = sampleSpacing;
    normal = normalize(centerNormal);
    depth = depthImage[pixel];
    normalPower = normalExponent;
    invTwoSigma2 = 1.0f / (2.0f * max(spatialSigma * spatialSigma, 0.01f));

    // Estimate the local depth slope so that the depth test does not reject
    // angled surfaces
    int2 pL = max(pixel - int2(1, 0), int2(0, 0));
    int2 pR = min(pixel + int2(1, 0), maxCoord);
    int2 pD = max(pixel - int2(0, 1), int2(0, 0));
    int2 pU = min(pixel + int2(0, 1), maxCoord);
    float2 previous = float2(depthImage[pL], depthImage[pD]);
    float2 next = float2(depthImage[pR], depthImage[pU]);
    // Next to a silhouette only the flatter side stays on the surface. The
    // image border has one side.
    float2 before = depth - previous;
    float2 after = next - depth;
    bool2 useBefore = (abs(before) < abs(after) && pixel > int2(0, 0)) ||
                      pixel == maxCoord;
    depthSlope = select(useBefore, before, after);
    float baseSlope = max(abs(depthSlope.x), abs(depthSlope.y));
    // 1 - depth is proportional to 1 / distance when the far plane is far, so
    // the tolerance is a share of the view distance
    float tolerance = (1.0f - depth) * 0.005f;
    depthSigma =
        max((baseSlope * float(spacing) + tolerance) * depthScale, 1e-7f);
  }

  int2 sampleCoord(int2 tap)
  {
    return clamp(center + tap * spacing, int2(0, 0), maxCoord);
  }

  // Zero for background samples, which have no normal.
  float weight(int2 tap, float3 sampleNormal, float sampleDepth)
  {
    if (dot(sampleNormal, sampleNormal) < 0.01f)
      return 0.0f;

    float wSpatial = exp(-float(tap.x * tap.x + tap.y * tap.y) * invTwoSigma2);
    // Never 0, because pow(0, 0) is NaN on some GPUs
    float cosAngle = max(dot(normal, normalize(sampleNormal)), 1e-4f);
    float wNormal = pow(cosAngle, normalPower);

    int2 offset = tap * spacing;
    float expectedDepth = depth + depthSlope.x * float(offset.x) +
                          depthSlope.y * float(offset.y);
    float wDepth = exp(-abs(sampleDepth - expectedDepth) / depthSigma);
    return wSpatial * wNormal * wDepth;
  }
};

#endif
