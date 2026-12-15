#ifndef POINT_LIGHT_H
#define POINT_LIGHT_H 1

#include "include/light/light_sample.h.slang"

/**********************************************************/
LightSample evalPointLightGeometry(PunctualLight light, float3 worldPos,
                                   out float attenuation)
/**********************************************************/
{
  LightSample result = {};
  result.color = light.color;
  result.pdf = 1.0;
  result.isDelta = true;
  float3 toLight = light.position - worldPos;
  float distSq = dot(toLight, toLight);
  float dist = sqrt(distSq);
  result.type = LightType::ePoint;
  result.position = light.position;
  result.direction = toLight / dist;
  attenuation = 1.0 / max(0.01, distSq);
  return result;
}

/**********************************************************/
LightSample evalPointLight(PunctualLight light, float3 worldPos)
/**********************************************************/
{
  float attenuation;
  LightSample result = evalPointLightGeometry(light, worldPos, attenuation);
  result.intensity = light.intensity * attenuation;
  return result;
}

#endif
