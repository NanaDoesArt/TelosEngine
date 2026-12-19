#include "Async/ThreadContext.h"

#include "Logging/Log.h"

namespace
{
    // Keep TLS storage inside Core's implementation. Exporting a thread_local
    // static data member from a Windows DLL triggers MSVC C2492.
    thread_local EThreadRole GCurrentThreadRole = EThreadRole::Unknown;
}

void FThreadContext::BindCurrentThread(EThreadRole Role)
{
    GCurrentThreadRole = Role;
}

EThreadRole FThreadContext::GetCurrentThreadRole()
{
    return GCurrentThreadRole;
}

bool FThreadContext::IsGameThread()
{
    return GCurrentThreadRole == EThreadRole::Game;
}

bool FThreadContext::IsWorkerThread()
{
    return GCurrentThreadRole == EThreadRole::Worker;
}

bool FThreadContext::IsRenderThread()
{
    return GCurrentThreadRole == EThreadRole::Render;
}

bool FThreadContext::IsRHIThread()
{
    return GCurrentThreadRole == EThreadRole::RHI;
}

bool FThreadContext::CheckGameThread(const char* Operation)
{
    if (IsGameThread())
        return true;

    TELOS_LOG(LogCore, Fatal,
        "[ThreadContext] Thread ownership violation: '{}' must run on the Game Thread (current role: {}).",
        Operation ? Operation : "<unknown>",
        static_cast<uint32_t>(GCurrentThreadRole));
    return false;
}

bool FThreadContext::CheckRenderThread(const char* Operation)
{
    if (IsRenderThread())
        return true;

    TELOS_LOG(LogCore, Fatal,
        "[ThreadContext] Thread ownership violation: '{}' must run on the Render Thread (current role: {}).",
        Operation ? Operation : "<unknown>",
        static_cast<uint32_t>(GCurrentThreadRole));
    return false;
}
