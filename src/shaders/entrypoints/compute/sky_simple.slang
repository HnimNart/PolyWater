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

[[vk::constant_id(0)]] const uint kWorkgroupSize = 16;

#include "include/light/envmap.h.slang"
#include "include/light/simple_sky.h.slang"
#include "shared/bindings.h"
#include "shared/structs.h"

[[vk::binding(SkyBindings::eSkyOutImage, 1)]] RWTexture2D<float4> outImage;

/**********************************************************/
[shader("compute")]
[numthreads(kWorkgroupSize, kWorkgroupSize, 1)]
void main(uint3 globalThreadID: SV_DispatchThreadID)
/**********************************************************/
{
    uint2 imageSize;
    outImage.GetDimensions(imageSize.x, imageSize.y);

    if (globalThreadID.x >= imageSize.x || globalThreadID.y >= imageSize.y)
        return;

    float2 screenPos = (float2(globalThreadID.xy) + 0.5F) / float2(imageSize) * 2.0 - 1.0;

    SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
    float4 target = mul(float4(screenPos, 1.0F, 1.0F), sceneInfo->projInvMatrix);
    float3 rayDir = normalize(mul(float4(target.xyz, 0.0F), sceneInfo->viewInvMatrix).xyz);

    float3 skyColor;
    if (sceneInfo->light.useEnv == 1)
    {
        EnvmapSampler env = EnvmapSampler(sceneInfo->light.envmapLight, textures);
        skyColor = env.eval(float3(0.0f), rayDir).color;
    }
    else
    {
        SimpleSkySampler sky = SimpleSkySampler(sceneInfo->light.skySimpleParam);
        skyColor = sky.eval(float3(0.0f), rayDir).color;
    }

    outImage[int2(globalThreadID.xy)] = float4(skyColor, 1);
}

