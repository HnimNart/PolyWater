#ifndef DIRECTIONAL_LIGHT_H
#define DIRECTIONAL_LIGHT_H 1

#include "include/light/light_sample.h.slang"

LightSample evalDirectionalLight(PunctualLight light, float3 worldPos)
{
  LightSample result;
  result.color = light.color;
  result.pdf = 1.0;
  result.isDelta = true;
  result.direction = normalize(light.direction);
  result.intensity = light.intensity;
  result.position = worldPos + result.direction * INFINITE;
  result.type = LightType::eDirectional;
  return result;
}

#endif
