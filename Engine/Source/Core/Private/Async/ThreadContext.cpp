#include "Async/ThreadContext.h"

#include "Logging/Log.h"

thread_local EThreadRole FThreadContext::CurrentRole = EThreadRole::Unknown;

void FThreadContext::BindCurrentThread(EThreadRole Role)
{
    CurrentRole = Role;
}

EThreadRole FThreadContext::GetCurrentThreadRole()
{
    return CurrentRole;
}

bool FThreadContext::IsGameThread()
{
    return CurrentRole == EThreadRole::Game;
}

bool FThreadContext::IsWorkerThread()
{
    return CurrentRole == EThreadRole::Worker;
}

bool FThreadContext::IsRenderThread()
{
    return CurrentRole == EThreadRole::Render;
}

bool FThreadContext::IsRHIThread()
{
    return CurrentRole == EThreadRole::RHI;
}

bool FThreadContext::CheckGameThread(const char* Operation)
{
    if (IsGameThread())
        return true;

    TELOS_LOG(LogCore, Fatal,
        "[ThreadContext] Thread ownership violation: '{}' must run on the Game Thread (current role: {}).",
        Operation ? Operation : "<unknown>",
        static_cast<uint32_t>(CurrentRole));
    return false;
}

bool FThreadContext::CheckRenderThread(const char* Operation)
{
    if (IsRenderThread())
        return true;

    TELOS_LOG(LogCore, Fatal,
        "[ThreadContext] Thread ownership violation: '{}' must run on the Render Thread (current role: {}).",
        Operation ? Operation : "<unknown>",
        static_cast<uint32_t>(CurrentRole));
    return false;
}
