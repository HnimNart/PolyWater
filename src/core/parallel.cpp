#include "parallel.hpp"

#include <BS_thread_pool.hpp>

namespace core
{

/**********************************************************/
void parallelFor(size_t count, const std::function<void(size_t)>& task)
/**********************************************************/
{
  if (count <= 1 || BS::this_thread::get_index().has_value())
  {
    for (size_t i = 0; i < count; ++i)
    {
      task(i);
    }
    return;
  }

  static BS::thread_pool pool;
  // One block per index, because the cost of the tasks can differ a lot
  auto futures = pool.submit_loop<size_t>(0, count, task, count);
  // The tasks use the caller's data, so all have to finish before a rethrow
  futures.wait();
  futures.get();
}

}  // namespace core
