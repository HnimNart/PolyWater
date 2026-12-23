#include <gtest/gtest.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "core/hash.hpp"

namespace
{
/**********************************************************/
std::pair<uint64_t, uint64_t> hashOf(const std::vector<uint8_t>& bytes)
/**********************************************************/
{
  core::ContentHash hash;
  hash.add(bytes.data(), bytes.size());
  return {hash.low(), hash.high()};
}
}  // namespace

/**********************************************************/
TEST(ContentHash, detectsAChangeInEveryByte)
/**********************************************************/
{
  // Not a multiple of the word size, so this covers the last partial word too
  const std::vector<uint8_t> original(27, 1);
  EXPECT_EQ(hashOf(original), hashOf(original));
  for (size_t i = 0; i < original.size(); ++i)
  {
    auto changed = original;
    changed[i] ^= 0x80;
    EXPECT_NE(hashOf(changed).first, hashOf(original).first) << i;
    EXPECT_NE(hashOf(changed).second, hashOf(original).second) << i;
  }
}

/**********************************************************/
TEST(ContentHash, topBitsOfTwoWordsDoNotCancelOut)
/**********************************************************/
{
  const std::vector<uint8_t> original(32, 0);
  auto changed = original;
  changed[7] ^= 0x80;
  changed[15] ^= 0x80;
  EXPECT_NE(hashOf(changed).first, hashOf(original).first);
  EXPECT_NE(hashOf(changed).second, hashOf(original).second);
}
