#include "lightmap_surface.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>

#include <glm/gtc/matrix_inverse.hpp>

namespace scene
{
namespace
{

/**********************************************************/
float edge(const glm::vec2& a, const glm::vec2& b, const glm::vec2& p)
/**********************************************************/
{
  return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

/**********************************************************/
bool finite(const glm::vec3& value)
/**********************************************************/
{
  return std::isfinite(value.x) && std::isfinite(value.y) &&
         std::isfinite(value.z);
}

}  // namespace

/**********************************************************/
LightmapSurface generateLightmapSurface(const LightmapUvMesh& mesh,
                                        std::span<const glm::vec3> positions,
                                        std::span<const glm::vec3> normals,
                                        const glm::mat4& transform)
/**********************************************************/
{
  if (mesh.width == 0 || mesh.height == 0 || mesh.width > 8192 ||
      mesh.height > 8192 || mesh.indices.empty() ||
      mesh.indices.size() % 3 != 0 ||
      (!normals.empty() && normals.size() != positions.size()))
    throw std::invalid_argument("Invalid lightmap surface input");

  const glm::mat3 linear(transform);
  const float determinant = glm::determinant(linear);
  if (!std::isfinite(determinant) || determinant == 0.0f)
    throw std::invalid_argument("Lightmap instance transform is singular");
  const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));

  LightmapSurface result;
  result.samples.resize(size_t(mesh.width) * mesh.height);
  for (size_t triangle = 0; triangle < mesh.indices.size(); triangle += 3)
  {
    glm::vec2 uv[3];
    glm::vec3 worldPosition[3];
    glm::vec3 worldNormal[3];
    uint32_t chart = 0;
    for (size_t corner = 0; corner < 3; ++corner)
    {
      const uint32_t index = mesh.indices[triangle + corner];
      if (index >= mesh.vertices.size())
        throw std::invalid_argument("Lightmap vertex index is out of bounds");
      const LightmapUvVertex& vertex = mesh.vertices[index];
      if (vertex.sourceVertex >= positions.size() ||
          !std::isfinite(vertex.uv.x) || !std::isfinite(vertex.uv.y) ||
          vertex.uv.x < 0.0f || vertex.uv.x > 1.0f || vertex.uv.y < 0.0f ||
          vertex.uv.y > 1.0f || (corner && vertex.chart != chart))
        throw std::invalid_argument("Invalid lightmap vertex or chart");
      chart = vertex.chart;
      uv[corner] = vertex.uv * glm::vec2(mesh.width, mesh.height);
      worldPosition[corner] = glm::vec3(
          transform * glm::vec4(positions[vertex.sourceVertex], 1.0f));
      if (!finite(worldPosition[corner]))
        throw std::invalid_argument("Non-finite lightmap surface position");
      if (!normals.empty())
      {
        worldNormal[corner] = normalMatrix * normals[vertex.sourceVertex];
        if (!finite(worldNormal[corner]) ||
            glm::dot(worldNormal[corner], worldNormal[corner]) == 0.0f)
          throw std::invalid_argument("Invalid lightmap surface normal");
      }
    }

    const float area = edge(uv[0], uv[1], uv[2]);
    const glm::vec3 geometricNormal =
        glm::cross(worldPosition[1] - worldPosition[0],
                   worldPosition[2] - worldPosition[0]);
    if (!std::isfinite(area))
      throw std::invalid_argument("Invalid lightmap UV triangle " +
                                  std::to_string(triangle / 3));
    if (area == 0.0f)
    {
      ++result.skippedUvTriangles;
      continue;
    }
    if (!finite(geometricNormal) ||
        glm::dot(geometricNormal, geometricNormal) == 0.0f)
      throw std::invalid_argument("Degenerate world-space triangle " +
                                  std::to_string(triangle / 3));
    if (normals.empty())
      std::fill(std::begin(worldNormal), std::end(worldNormal),
                glm::normalize(geometricNormal));

    const glm::vec2 lower = glm::min(uv[0], glm::min(uv[1], uv[2]));
    const glm::vec2 upper = glm::max(uv[0], glm::max(uv[1], uv[2]));
    const int minX = std::max(0, int(std::ceil(lower.x - 0.5f)));
    const int minY = std::max(0, int(std::ceil(lower.y - 0.5f)));
    const int maxX =
        std::min(int(mesh.width) - 1, int(std::floor(upper.x - 0.5f)));
    const int maxY =
        std::min(int(mesh.height) - 1, int(std::floor(upper.y - 0.5f)));
    for (int y = minY; y <= maxY; ++y)
    {
      for (int x = minX; x <= maxX; ++x)
      {
        const glm::vec2 point(float(x) + 0.5f, float(y) + 0.5f);
        const float a = edge(uv[1], uv[2], point) / area;
        const float b = edge(uv[2], uv[0], point) / area;
        const float c = 1.0f - a - b;
        if (a < 0.0f || b < 0.0f || c < 0.0f)
          continue;
        LightmapSurfaceSample& sample =
            result.samples[size_t(y) * mesh.width + x];
        if (sample.covered)
        {
          if (sample.chart != chart)
            throw std::runtime_error("Lightmap charts overlap");
          continue;
        }
        const glm::vec3 normal =
            a * worldNormal[0] + b * worldNormal[1] + c * worldNormal[2];
        if (!finite(normal) || glm::dot(normal, normal) == 0.0f)
          throw std::runtime_error("Invalid interpolated lightmap normal");
        sample.position =
            a * worldPosition[0] + b * worldPosition[1] + c * worldPosition[2];
        sample.normal = glm::normalize(normal);
        sample.geometricNormal = glm::normalize(geometricNormal);
        if (glm::dot(sample.geometricNormal, sample.normal) < 0.0f)
          sample.geometricNormal = -sample.geometricNormal;
        sample.chart = chart;
        sample.covered = true;
      }
    }
  }
  return result;
}

/**********************************************************/
void denoiseLightmap(uint32_t width, uint32_t height,
                     std::span<const LightmapSurfaceSample> surface,
                     std::span<glm::vec4> irradiance, float strength)
/**********************************************************/
{
  if (width == 0 || height == 0 || width > 8192 || height > 8192 ||
      surface.size() != size_t(width) * height ||
      irradiance.size() != surface.size() || !std::isfinite(strength) ||
      strength < 0.0f || strength > 1.0f)
    throw std::invalid_argument("Invalid lightmap denoising input");

  for (size_t i = 0; i < surface.size(); ++i)
  {
    if (!surface[i].covered)
      continue;
    const auto& sample = surface[i];
    const auto color = irradiance[i];
    if (!finite(glm::vec3(color)) || !std::isfinite(color.w) || color.x < 0 ||
        color.y < 0 || color.z < 0)
      throw std::runtime_error("Lightmap contains invalid irradiance");
    if (!finite(sample.position) || !finite(sample.normal) ||
        !finite(sample.geometricNormal) ||
        glm::dot(glm::dvec3(sample.normal), glm::dvec3(sample.normal)) == 0.0 ||
        glm::dot(glm::dvec3(sample.geometricNormal),
                 glm::dvec3(sample.geometricNormal)) == 0.0)
      throw std::invalid_argument("Invalid lightmap denoising surface");
  }
  if (strength == 0.0f)
    return;

  // Estimate a world-space texel size per chart, robust to isolated UV jumps.
  std::map<uint32_t, std::vector<double>> distances;
  for (uint32_t y = 0; y < height; ++y)
  {
    for (uint32_t x = 0; x < width; ++x)
    {
      const size_t index = size_t(y) * width + x;
      if (!surface[index].covered)
        continue;
      const auto addDistance = [&](size_t neighbor)
      {
        if (!surface[neighbor].covered ||
            surface[neighbor].chart != surface[index].chart)
          return;
        const double distance =
            glm::length(glm::dvec3(surface[index].position) -
                        glm::dvec3(surface[neighbor].position));
        if (distance > 0.0)
          distances[surface[index].chart].push_back(distance);
      };
      if (x + 1 < width)
        addDistance(index + 1);
      if (y + 1 < height)
        addDistance(index + width);
    }
  }
  std::map<uint32_t, double> chartScale;
  for (auto& [chart, values] : distances)
  {
    auto median = values.begin() + (values.size() - 1) / 2;
    std::nth_element(values.begin(), median, values.end());
    chartScale.emplace(chart, *median);
  }

  const std::vector<glm::vec4> source(irradiance.begin(), irradiance.end());
  constexpr int radius = 2;
  for (uint32_t y = 0; y < height; ++y)
  {
    for (uint32_t x = 0; x < width; ++x)
    {
      const size_t index = size_t(y) * width + x;
      const auto& center = surface[index];
      if (!center.covered)
        continue;
      const auto scale = chartScale.find(center.chart);
      if (scale == chartScale.end())
        continue;
      const glm::dvec3 normal = glm::normalize(glm::dvec3(center.normal));
      const glm::dvec3 geometricNormal =
          glm::normalize(glm::dvec3(center.geometricNormal));
      glm::dvec3 sum(0.0);
      double weightSum = 0.0;
      for (int dy = -radius; dy <= radius; ++dy)
      {
        for (int dx = -radius; dx <= radius; ++dx)
        {
          const int px = int(x) + dx;
          const int py = int(y) + dy;
          if (px < 0 || py < 0 || px >= int(width) || py >= int(height))
            continue;
          const size_t neighbor = size_t(py) * width + px;
          const auto& sample = surface[neighbor];
          if (!sample.covered || sample.chart != center.chart)
            continue;
          const double normalDot = std::max(
              0.0, glm::dot(normal, glm::normalize(glm::dvec3(sample.normal))));
          const double geometricDot = std::max(
              0.0,
              glm::dot(geometricNormal,
                       glm::normalize(glm::dvec3(sample.geometricNormal))));
          const double distance = glm::length(glm::dvec3(center.position) -
                                              glm::dvec3(sample.position)) /
                                  (2.0 * scale->second);
          const double weight = std::exp(-0.5 * (double(dx * dx + dy * dy) +
                                                 distance * distance)) *
                                std::pow(normalDot * geometricDot, 32.0);
          sum += glm::dvec3(source[neighbor]) * weight;
          weightSum += weight;
        }
      }
      const glm::dvec3 filtered = sum / weightSum;
      irradiance[index] =
          glm::vec4(glm::vec3(glm::mix(glm::dvec3(source[index]), filtered,
                                       double(strength))),
                    source[index].w);
    }
  }
}

/**********************************************************/
void dilateLightmap(uint32_t width, uint32_t height,
                    std::span<const LightmapSurfaceSample> surface,
                    std::span<glm::vec4> irradiance, uint32_t padding)
/**********************************************************/
{
  if (width == 0 || height == 0 || width > 8192 || height > 8192 ||
      padding > 32 || surface.size() != size_t(width) * height ||
      irradiance.size() != surface.size())
    throw std::invalid_argument("Invalid lightmap dilation input");

  for (size_t i = 0; i < surface.size(); ++i)
  {
    if (!surface[i].covered)
      continue;
    const auto color = irradiance[i];
    if (!finite(glm::vec3(color)) || !std::isfinite(color.w) || color.x < 0 ||
        color.y < 0 || color.z < 0)
      throw std::runtime_error("Lightmap contains invalid irradiance");
  }

  for (uint32_t y = 0; y < height; ++y)
  {
    for (uint32_t x = 0; x < width; ++x)
    {
      const size_t index = size_t(y) * width + x;
      if (surface[index].covered)
        continue;

      int bestDistance = std::numeric_limits<int>::max();
      size_t nearest = 0;
      uint32_t chart = 0;
      bool ambiguous = false;
      const int radius = int(padding);
      for (int dy = -radius; dy <= radius; ++dy)
      {
        for (int dx = -radius; dx <= radius; ++dx)
        {
          const int px = int(x) + dx;
          const int py = int(y) + dy;
          if (px < 0 || py < 0 || px >= int(width) || py >= int(height))
            continue;
          const size_t neighbor = size_t(py) * width + px;
          if (!surface[neighbor].covered)
            continue;
          const int distance = dx * dx + dy * dy;
          if (distance < bestDistance)
          {
            bestDistance = distance;
            nearest = neighbor;
            chart = surface[neighbor].chart;
            ambiguous = false;
          }
          else if (distance == bestDistance && surface[neighbor].chart != chart)
          {
            ambiguous = true;
          }
        }
      }
      if (bestDistance != std::numeric_limits<int>::max() && !ambiguous)
        irradiance[index] = irradiance[nearest];
    }
  }
}

}  // namespace scene
