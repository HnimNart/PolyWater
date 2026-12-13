#include "shared/lightmap_preview.h"

[[vk::push_constant]] LightmapPreviewPush preview;

struct VertexOutput
{
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

/**********************************************************/
[shader("vertex")] VertexOutput vertexMain(uint vertexIndex
                                           : SV_VertexID)
/**********************************************************/
{
  VertexOutput output;
  float3 position = preview.buffer.readAt<float3>(
      preview.positionOffset + vertexIndex * preview.positionStride);
  output.uv = preview.buffer.readAt<float2>(
      preview.uvOffset + vertexIndex * preview.uvStride);
  output.position = mul(float4(position, 1.0f), preview.mvp);
  return output;
}

    /**********************************************************/
    [shader("pixel")] float4 fragmentMain(VertexOutput input) : SV_Target0
    /**********************************************************/
{
  float2 texel = input.uv * float2(preview.atlasWidth, preview.atlasHeight);
  float2 footprint = max(fwidth(texel), float2(0.00001f));
  float2 distanceToEdge = abs(frac(texel + 0.5f) - 0.5f);
  float2 line =
      1.0f - smoothstep(0.25f * footprint, 1.25f * footprint, distanceToEdge);
  float visibility =
      1.0f - smoothstep(0.5f, 1.0f, max(footprint.x, footprint.y));
  float alpha = max(line.x, line.y) * visibility * preview.color.a;
  return float4(preview.color.rgb, alpha);
}
