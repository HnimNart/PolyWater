#pragma once

// Find the CDF interval containing u, skipping zero-probability intervals.
inline int findCdfInterval(float* cdf, int size, float u)
{
  int low = 0;
  int high = size - 1;
  while (low < high)
  {
    int mid = (low + high) / 2;
    if (cdf[mid] <= u)
      low = mid + 1;
    else
      high = mid;
  }
  int index = low - 1;
  return index < 0 ? 0 : (index >= size - 1 ? size - 2 : index);
}
