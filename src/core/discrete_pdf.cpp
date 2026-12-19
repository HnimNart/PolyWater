#include "discrete_pdf.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

std::vector<AliasTableEntry> buildAliasTable(const std::vector<float>& cdf)
{
  if (cdf.size() < 2 || cdf.size() - 1 > std::numeric_limits<uint32_t>::max() ||
      !std::isfinite(cdf.front()) || !std::isfinite(cdf.back()) ||
      cdf.back() <= cdf.front())
    return {};

  const size_t n = cdf.size() - 1;
  const double total = double(cdf.back()) - double(cdf.front());
  std::vector<double> scaled(n);
  std::vector<size_t> small, large;
  std::vector<AliasTableEntry> table(n);
  for (size_t i = 0; i < n; ++i)
  {
    double weight = double(cdf[i + 1]) - double(cdf[i]);
    if (!std::isfinite(weight) || weight < 0.0)
      return {};
    scaled[i] = weight * double(n) / total;
    (scaled[i] < 1.0 ? small : large).push_back(i);
  }
  while (!small.empty() && !large.empty())
  {
    size_t s = small.back();
    size_t l = large.back();
    small.pop_back();
    large.pop_back();
    table[s] = {float(std::clamp(scaled[s], 0.0, 1.0)), uint32_t(l)};
    scaled[l] = (scaled[l] + scaled[s]) - 1.0;
    (scaled[l] < 1.0 ? small : large).push_back(l);
  }
  for (size_t i : small)
    table[i] = {1.0f, uint32_t(i)};
  for (size_t i : large)
    table[i] = {1.0f, uint32_t(i)};
  return table;
}

DiscretePDF::DiscretePDF(const std::vector<float>& weights) : sum(0.0f)
{
  build(weights);
}

void DiscretePDF::build(const std::vector<float>& weights)
{
  size_t n = weights.size();
  cdf.resize(n + 1);
  pmf.resize(n);

  cdf[0] = 0.0f;
  for (size_t i = 0; i < n; ++i)
  {
    pmf[i] = weights[i];
    cdf[i + 1] = cdf[i] + weights[i];
  }

  sum = cdf[n];

  // Normalize the CDF so the last element is 1.0
  if (sum > 0.0f)
  {
    for (float& val : cdf)
      val /= sum;
    for (float& val : pmf)
      val /= sum;
  }
}

int DiscretePDF::sample(float u, float& pdf) const
{
  if (sum <= 0.0f)
    return -1;

  // Binary search to find the first element > u
  auto it = std::upper_bound(cdf.begin(), cdf.end(), u);
  int index = std::clamp(static_cast<int>(std::distance(cdf.begin(), it) - 1),
                         0, static_cast<int>(pmf.size() - 1));

  pdf = pmf[index];
  return index;
}
