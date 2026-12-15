#include "include/light/simple_sky.h.slang"
#include "include/light/envmap.h.slang"
#include "entrypoints/raytrace/ray_common.h.slang"


/**********************************************************/
[shader("miss")] void rmissMain(inout HitPayload payload)
/**********************************************************/
{
  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  Light light = sceneInfo->light;

  if (payload.emit == 0)
  {
    payload.stop = true;
    return;
  }

  LightStrategySampler strategySampler = LightStrategySampler(light);
  bool useMis = pushConst.renderParams.misEnabled != 0;
  float3 rayDirection = WorldRayDirection();

  if (light.useEnv == 1)
  {
    EnvmapSampler env = EnvmapSampler(light.envmapLight, textures);
    LightSample light = env.eval(WorldRayOrigin(), rayDirection);
    float env_pdf = light.pdf;
    payload.color +=
        bsdfDirectLightWeight(payload.previousBsdfPdf,
                              strategySampler.pdf(LightStrategy::eEnvironment) *
                                  env_pdf,
                              useMis) *
        light.color * light.intensity * payload.weight;
  }
  else if (light.useSky == 1)
  {
    SimpleSkySampler sky = SimpleSkySampler(light.skySimpleParam);
    LightSample light = sky.eval(WorldRayOrigin(), rayDirection);
    payload.color +=
        bsdfDirectLightWeight(
            payload.previousBsdfPdf,
            strategySampler.pdf(LightStrategy::eSky) * light.pdf, useMis) *
        light.color * light.intensity * payload.weight;
  }
  else
  {
    payload.color += light.backgroundColor * payload.weight;
  }

  payload.stop = true;
}
