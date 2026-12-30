#ifndef LIGHT_SAMPLE_H
#define LIGHT_SAMPLE_H 1


struct LightSample
{
  float3 position;
  float intensity;
  float3 direction;
  // Conditional probability mass for delta lights; otherwise a solid-angle
  // density. The outer light-strategy selection probability is not included.
  float pdf;
  bool isDelta;
  int type;
  float3 color;
};

// Raster lamp lighting with and without its shadows. Only `shadowed` is noisy.
struct ShadowedLighting
{
  float3 unshadowed;
  float3 shadowed;
};

#endif
