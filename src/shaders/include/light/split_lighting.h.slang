#ifndef SPLIT_LIGHTING_H
#define SPLIT_LIGHTING_H 1

#include "include/light/light_sample.h.slang"

// Lighting of a surface with the noisy parts kept apart, so that they can be
// blurred on their own. Any pipeline can fill this in and hand it to
// shadow_denoise.slang; see docs/shadow_denoiser.md.
struct SplitLighting
{
  float3 sharp;  // Free of noise: sun, lightmap, emission, flat ambient
  ShadowedLighting lamps;
  float3 environment;
  bool receivesEnvironment;  // False for surfaces like emissives

  float3 combined() { return sharp + lamps.shadowed + environment; }
};

// The lighting as it is stored in the images of the same names
struct SplitLightingTexels
{
  float4 sharp;
  float4 unshadowed;
  float4 shadowRatio;
  float4 skyLight;  // Alpha is 0 if the surface receives none
};

// The environment light is stored without the albedo, to keep textures sharp.
// The minimum keeps dark surfaces from dividing by almost zero.
/**********************************************************/
float3 demodulationAlbedo(float3 albedo)
/**********************************************************/
{
  return max(albedo, float3(0.05f));
}

/**********************************************************/
SplitLightingTexels packSplitLighting(SplitLighting lighting, float3 albedo)
/**********************************************************/
{
  // An infinity in the half-float images would turn into a NaN
  const float maxHalf = 65504.0f;

  float3 unshadowed = lighting.lamps.unshadowed;
  float3 ratio = select(unshadowed > float3(0.0f),
                        lighting.lamps.shadowed / unshadowed, float3(1.0f));
  float3 skyLight = lighting.environment / demodulationAlbedo(albedo);

  SplitLightingTexels texels;
  texels.sharp = float4(lighting.sharp, 1.0f);
  texels.unshadowed = float4(min(unshadowed, float3(maxHalf)), 1.0f);
  texels.shadowRatio = float4(ratio, 1.0f);
  texels.skyLight = float4(min(skyLight, float3(maxHalf)),
                           lighting.receivesEnvironment ? 1.0f : 0.0f);
  return texels;
}

// The reverse of packSplitLighting
/**********************************************************/
float3 combineSplitLighting(SplitLightingTexels texels, float3 albedo)
/**********************************************************/
{
  return texels.sharp.rgb + (texels.unshadowed.rgb * texels.shadowRatio.rgb +
                             texels.skyLight.rgb * demodulationAlbedo(albedo));
}

#endif
