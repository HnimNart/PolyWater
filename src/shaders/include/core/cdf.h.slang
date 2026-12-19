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

#if defined(__SLANG__)
// Sample an alias table. count must be positive and u in [0, 1).
inline uint sampleAliasIndex(Ptr<LightAliasEntry> table, uint count, float u)
{
  float scaled = min(u, 0.99999994f) * float(count);
  uint column = min(uint(scaled), count - 1);
  float fraction = scaled - float(column);
  LightAliasEntry entry = table[column];
  return fraction < entry.probability ? column : entry.alias;
}

// count must be positive. cdf contains count + 1 entries.
__generic<T> T sampleAliasTable(Ptr<T> items, Ptr<LightAliasEntry> table,
                                float* cdf, uint count, float u,
                                out float selectionPdf)
{
  uint index = sampleAliasIndex(table, count, u);
  selectionPdf = cdf[index + 1] - cdf[index];
  return items[index];
}
#endif
