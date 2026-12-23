#pragma once

#include <cstdint>
#include <cstring>

namespace core
{

// Fast 128-bit content hash for caches. Not for untrusted input.
// Splitting the same data over several calls can change the result, so hash the
// size of variable-length data as well.
class ContentHash
{
public:
  /**********************************************************/
  void add(const void* data, size_t size) noexcept
  /**********************************************************/
  {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (; size >= sizeof(uint64_t); size -= sizeof(uint64_t))
    {
      uint64_t word;
      std::memcpy(&word, bytes, sizeof(word));
      mix(word);
      bytes += sizeof(word);
    }
    if (size > 0)
    {
      uint64_t word = 0;
      std::memcpy(&word, bytes, size);
      mix(word);
    }
  }

  /**********************************************************/
  [[nodiscard]] uint64_t low() const noexcept
  /**********************************************************/
  {
    return m_low;
  }

  /**********************************************************/
  [[nodiscard]] uint64_t high() const noexcept
  /**********************************************************/
  {
    return m_high;
  }

private:
  /**********************************************************/
  void mix(uint64_t word) noexcept
  /**********************************************************/
  {
    // A multiplication only carries upwards. Without the shifts, two changed
    // sign bits could cancel each other out.
    m_low = (m_low ^ word) * 1099511628211ULL;
    m_low ^= m_low >> 32;
    m_high = (m_high ^ (word + 1)) * 14029467366897019727ULL;
    m_high ^= m_high >> 32;
  }

  uint64_t m_low = 14695981039346656037ULL;
  uint64_t m_high = 7809847782465536322ULL;
};

}  // namespace core
