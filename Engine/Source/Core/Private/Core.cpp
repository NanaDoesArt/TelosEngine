// The Core module is a normal module in every respect. It owns the allocator, containers,
// logging and the module loader; it does not know that objects exist.
//
// The object runtime used to be initialized here. It now lives in Engine::Object, which is a
// client of the module manager and registers an IModuleRuntime in its own PrepareModule.
#include "Core.h"
#include "Delegates/Delegate.h"
#include <atomic>

FDelegateHandle FDelegateHandle::Generate()
{
    static std::atomic<uint64_t> NextID{ 1 };
    return FDelegateHandle{ NextID.fetch_add(1, std::memory_order_relaxed) };
}

class FCoreModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Core] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_Core] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FCoreModule)
