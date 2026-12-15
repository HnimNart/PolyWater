#ifndef SPOT_LIGHT_H
#define SPOT_LIGHT_H 1

#include "include/light/point_light.h.slang"

LightSample evalSpotLight(PunctualLight light, float3 worldPos)
{
  float attenuation;
  LightSample result = evalPointLightGeometry(light, worldPos, attenuation);
  result.type = LightType::eSpot;
  float theta = dot(-result.direction, normalize(light.direction));
  float angleCos = cos(light.coneAngle);
  float spotFactor = clamp((theta - angleCos) / (1.0 - angleCos), 0.0, 1.0);
  attenuation *= spotFactor;
  result.intensity = light.intensity * attenuation;
  return result;
}

#endif
