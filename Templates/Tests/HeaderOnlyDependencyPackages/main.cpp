#include <rtm/vector4f.h>
#include <BS_thread_pool.hpp>

static_assert(BS_THREAD_POOL_VERSION_MAJOR == 4);

int main()
{
    BS::thread_pool pool(1);
    auto result = pool.submit_task([] { return 7; });
    return result.get() == 7 ? 0 : 1;
}
