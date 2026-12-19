#pragma once

#include "CoreAPI.h"

#include <cstdint>

// Thread roles describe ownership domains, not necessarily one thread per role.
// Worker tasks may run on any worker-pool thread; Game and Render each have one
// explicitly bound owner thread in the current execution model.
enum class EThreadRole : uint8_t
{
    Unknown,
    Game,
    Worker,
    Render,
    RHI
};

class Core_API FThreadContext
{
public:
    // Called once by the engine's owning thread during launch, and by dedicated
    // execution threads as they start.
    static void BindCurrentThread(EThreadRole Role);
    static EThreadRole GetCurrentThreadRole();

    static bool IsGameThread();
    static bool IsWorkerThread();
    static bool IsRenderThread();
    static bool IsRHIThread();

    // These checks log a fatal diagnostic on an ownership violation.
    static bool CheckGameThread(const char* Operation);
    static bool CheckRenderThread(const char* Operation);

private:
    static thread_local EThreadRole CurrentRole;
};
