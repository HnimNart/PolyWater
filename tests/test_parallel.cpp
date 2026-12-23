#include <gtest/gtest.h>

#include <atomic>
#include <numeric>
#include <stdexcept>
#include <vector>

#include "core/parallel.hpp"

/**********************************************************/
TEST(Parallel, callsEveryIndexOnce)
/**********************************************************/
{
  std::vector<int> calls(1000);
  core::parallelFor(calls.size(), [&](size_t i) { ++calls[i]; });
  EXPECT_EQ(calls, std::vector<int>(1000, 1));
  core::parallelFor(0, [](size_t) { FAIL(); });
}

/**********************************************************/
TEST(Parallel, supportsNestedCalls)
/**********************************************************/
{
  std::atomic<int> calls = 0;
  core::parallelFor(64, [&](size_t)
                    { core::parallelFor(8, [&](size_t) { ++calls; }); });
  EXPECT_EQ(calls, 64 * 8);
}

/**********************************************************/
TEST(Parallel, finishesAllTasksBeforeRethrowing)
/**********************************************************/
{
  std::atomic<int> calls = 0;
  EXPECT_THROW(core::parallelFor(100,
                                 [&](size_t i)
                                 {
                                   ++calls;
                                   if (i == 0)
                                     throw std::runtime_error("task failed");
                                 }),
               std::runtime_error);
  EXPECT_EQ(calls, 100);
}
