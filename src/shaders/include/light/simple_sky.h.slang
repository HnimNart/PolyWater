/*
 * Copyright (c) 2022-2025, NVIDIA CORPORATION.  All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * SPDX-FileCopyrightText: Copyright (c) 2022-2025, NVIDIA CORPORATION.
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef SIMPLE_SKY_H
#define SIMPLE_SKY_H 1

#include "include/constants.h.slang"
#include "include/light/light_sample.h.slang"
#include "shared/structs.h"

struct SimpleSkySampler
{
  SkySimpleParameters params;

  __init(SkySimpleParameters sky) { params = sky; }

  /**********************************************************/
  float3 evalBackground(float3 direction)
  /**********************************************************/
  {
    float3 skyColor = params.skyColor * params.brightness;
    float3 horizonColor = params.horizonColor * params.brightness;
    float3 groundColor = params.groundColor * params.brightness;
    float elevation =
        asin(clamp(dot(direction, params.directionUp), -1.0F, 1.0F));
    float top = smoothstep(0.F, params.horizonSize, elevation);
    float bottom = smoothstep(0.F, params.horizonSize, -elevation);
    return lerp(lerp(horizonColor, groundColor, bottom), skyColor, top);
  }

  /**********************************************************/
  float pdf(float3 direction)
  /**********************************************************/
  {
    float radius =
        clamp(params.angularSizeOfLight * 0.5f + params.glowSize, 0.001f, M_PI);
    float sinHalfRadius = sin(radius * 0.5f);
    float oneMinusCosRadius = 2.0f * sinHalfRadius * sinHalfRadius;
    float density = 0.5f / (4.0f * M_PI);
    if (dot(direction, normalize(params.sunDirection)) >=
        1.0f - oneMinusCosRadius)
      density += 0.5f / (M_TWO_PI * oneMinusCosRadius);
    return density;
  }

  /**********************************************************/
  LightSample eval(float3 worldPos, float3 direction)
  /**********************************************************/
  {
    float angleToLight =
        acos(clamp(dot(direction, params.sunDirection), 0.0F, 1.0F));
    float halfAngularSize = params.angularSizeOfLight * 0.5F;
    float glowInput =
        clamp(2.0F * (1.0F - smoothstep(halfAngularSize - params.glowSize,
                                        halfAngularSize + params.glowSize,
                                        angleToLight)),
              0.0F, 1.0F);
    float glowIntensity =
        params.glowIntensity * pow(glowInput, params.glowSharpness);

    LightSample result = {};
    result.direction = direction;
    result.position = worldPos + direction * 1e7f;
    result.color =
        evalBackground(direction) + glowIntensity * params.lightRadiance;
    result.intensity = 1.0f;
    result.pdf = pdf(direction);
    result.isDelta = false;
    result.type = LightType::eEnvironment;
    return result;
  }

  /**********************************************************/
  LightSample sample(float3 worldPos, float2 randomSample)
  /**********************************************************/
  {
    float3 sunDirection = normalize(params.sunDirection);
    float radius =
        clamp(params.angularSizeOfLight * 0.5f + params.glowSize, 0.001f, M_PI);
    float sinHalfRadius = sin(radius * 0.5f);
    float oneMinusCosRadius = 2.0f * sinHalfRadius * sinHalfRadius;
    float phi = M_TWO_PI * randomSample.y;
    float3 direction;

    if (randomSample.x < 0.5f)
    {
      float cosTheta = 1.0f - (randomSample.x * 2.0f) * oneMinusCosRadius;
      float sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
      float3 axis =
          abs(sunDirection.y) < 0.999f ? float3(0, 1, 0) : float3(1, 0, 0);
      float3 tangent = normalize(cross(axis, sunDirection));
      float3 bitangent = cross(sunDirection, tangent);
      direction = cosTheta * sunDirection +
                  sinTheta * (cos(phi) * tangent + sin(phi) * bitangent);
    }
    else
    {
      float cosTheta = 1.0f - 2.0f * ((randomSample.x - 0.5f) * 2.0f);
      float sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
      direction = float3(sinTheta * cos(phi), cosTheta, sinTheta * sin(phi));
    }

    return eval(worldPos, direction);
  }
};

#endif
