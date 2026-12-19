#pragma once

/**********************************************************/
inline float misWeight(float pdf, float otherPdf)
/**********************************************************/
{
  if (pdf <= 0.0f)
  {
    return 0.0f;
  }
  float ratio = otherPdf / pdf;
  return 1.0f / (1.0f + ratio * ratio);
}

/**********************************************************/
inline float lightSampleMisWeight(float lightPdf, float bsdfPdf, bool isDelta,
                                  bool useMis)
/**********************************************************/
{
  return isDelta || !useMis ? 1.0f : misWeight(lightPdf, bsdfPdf);
}

/**********************************************************/
inline float bsdfDirectLightWeight(float bsdfPdf, float lightPdf, bool useMis)
/**********************************************************/
{
  if (bsdfPdf <= 0.0f || lightPdf <= 0.0f)
    return 1.0f;
  return useMis ? misWeight(bsdfPdf, lightPdf) : 0.0f;
}
