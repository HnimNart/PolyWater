#pragma once

#include "shared/tonemapper_io.h.slang"
#include "include/core/cdf.h.slang"
#include "include/light/light_sample.h.slang"

struct EnvmapSampler
{
  EnvmapLight light;
  Sampler2D envTexture;

  __init(EnvmapLight envLight, Sampler2D envTextures[])
  {
    light = envLight;
    envTexture = envTextures[envLight.envTextureIdx];
  }

  // Pick a direction based on two random numbers [0, 1)
  /**********************************************************/
  LightSample sample(float3 worldPos, float2 randomSample)
  /**********************************************************/
  {
    randomSample = min(randomSample, float2(0.99999994f));

    // Find Row (V) using Marginal CDF
    int vIdx =
        findCdfInterval(light.cdfCols.get(), light.dims.y + 1, randomSample.y);
    float rowStart = light.cdfCols.get()[vIdx];
    float rowProbability = light.cdfCols.get()[vIdx + 1] - rowStart;
    float v = (float(vIdx) + (randomSample.y - rowStart) / rowProbability) /
              float(light.dims.y);

    // Find Column (U) using Conditional CDF
    float* rowCDF = light.cdfRows.at((vIdx * (light.dims.x + 1)));
    int uIdx = findCdfInterval(rowCDF, light.dims.x + 1, randomSample.x);
    float colStart = rowCDF[uIdx];
    float colProbability = rowCDF[uIdx + 1] - colStart;
    float u = (float(uIdx) + (randomSample.x - colStart) / colProbability) /
              float(light.dims.x);

    // Convert UV to Spherical Coordinates (Y-up)
    float phi = u * 2.0f * M_PI;
    float theta = v * M_PI;

    float sinTheta = sin(theta);
    float cosTheta = cos(theta);

    float3 localDir =
        float3(sinTheta * sin(phi), cosTheta, sinTheta * cos(phi));

    float3 direction = normalize(mul((float3x3) light.rotation, localDir));
    return eval(worldPos, direction);
  }

  // Evaluate the environment in a normalized world-space direction.
  /**********************************************************/
  LightSample eval(float3 worldPos, float3 wi)
  /**********************************************************/
  {
    float3 localDir = normalize(mul((float3x3) transpose(light.rotation), wi));

    float theta = acos(clamp(localDir.y, -1.0f, 1.0f));
    float phi = atan2(localDir.x, localDir.z);

    if (phi < 0.0f)
      phi += 2.0f * M_PI;

    float u = phi / (2.0f * M_PI);
    float v = theta / M_PI;

    LightSample result;
    result.direction = wi;
    result.position = worldPos + wi * 1e7f;
    result.color = envTexture.SampleLevel(float2(u, v), 0).rgb * light.scale;
    result.intensity = 1.0f;
    result.pdf = pdf(wi);
    result.isDelta = false;
    result.type = LightType::eEnvironment;
    return result;
  }

  // Average over the whole sphere. totalSum is weighted by sin(theta), whose
  // average over the rows is 2 / pi.
  /**********************************************************/
  float averageLuminance()
  /**********************************************************/
  {
    float texelCount = float(light.dims.x) * float(light.dims.y);
    return light.scale * light.totalSum * M_PI / (2.0f * max(texelCount, 1.0f));
  }

  // Evaluate PDF for MIS
  /**********************************************************/
  float pdf(float3 wi)
  /**********************************************************/
  {

    uint width = light.dims.x;
    uint height = light.dims.y;
    if (width == 0 || height == 0 || light.totalSum <= 0.0f)
      return 0.0f;

    float3 localDir = normalize(mul((float3x3) transpose(light.rotation), wi));

    float theta = acos(clamp(localDir.y, -1.0f, 1.0f));
    float sinTheta = sin(theta);

    // Handle the singularity at the poles
    if (sinTheta <= 1e-6f)
      return 0.0f;

    float phi = atan2(localDir.x, localDir.z);
    if (phi < 0.0f)
      phi += 2.0f * M_PI;
    uint x = min(uint(phi / (2.0f * M_PI) * width), width - 1);
    uint y = min(uint(theta / M_PI * height), height - 1);
    float* rowCDF = light.cdfRows.at(y * (width + 1));
    float rowProbability = light.cdfCols.get()[y + 1] - light.cdfCols.get()[y];
    float colProbability = rowCDF[x + 1] - rowCDF[x];
    return rowProbability * colProbability * float(width * height) /
           (2.0f * M_PI * M_PI * sinTheta);
  }
};
