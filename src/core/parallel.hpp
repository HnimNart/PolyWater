#pragma once

#include <cstddef>
#include <functional>

namespace core
{

// Calls task(0) to task(count - 1) on the shared thread pool and waits for all
// of them. Rethrows an exception of a task after the last one has finished.
// A nested call runs on the calling pool thread.
void parallelFor(size_t count, const std::function<void(size_t)>& task);

}  // namespace core
