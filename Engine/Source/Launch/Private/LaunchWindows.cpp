#include "Launch.h"

#if defined(TELOS_MODULE_BUILTIN)
#include "LaunchEngineLoop.h"
#include "Modules/ModuleManager.h"
#include <cstdio>

#if defined(_WIN32)
    #include <Windows.h>

    namespace
    {
        // Platform handlers only signal the loop. All engine and module teardown stays
        // on the main thread after Run() observes the request.
        BOOL WINAPI ConsoleInterruptHandler(DWORD EventType)
        {
            switch (EventType)
            {
            case CTRL_C_EVENT:
            case CTRL_BREAK_EVENT:
            case CTRL_CLOSE_EVENT:
            case CTRL_SHUTDOWN_EVENT:
                GEngineLoop.RequestExit();
                return TRUE;

            default:
                return FALSE;
            }
        }
    }
#endif

static int RunEngine(int argc, char* argv[])
{
#if defined(_WIN32)
    SetConsoleCtrlHandler(ConsoleInterruptHandler, TRUE);
#endif

    int ErrorLevel = GEngineLoop.PreInit(argc, argv);
    if (ErrorLevel == 0)
    {
        ErrorLevel = GEngineLoop.Init();
    }

    if (ErrorLevel == 0)
    {
        GEngineLoop.Start();
        if (GEngineLoop.GetExitCode() != 0)
            ErrorLevel = GEngineLoop.GetExitCode();
    }

    GEngineLoop.Shutdown();
    if (ErrorLevel == 0 && GEngineLoop.GetExitCode() != 0)
        ErrorLevel = GEngineLoop.GetExitCode();

#if defined(_WIN32)
    SetConsoleCtrlHandler(ConsoleInterruptHandler, FALSE);
#endif

    return ErrorLevel;
}

#if defined(TELOS_MODULE_BUILTIN)
// The entry-point module is compiled directly into the executable. It owns the
// process entry point; ordinary game projects do not provide or forward main().
int main(int argc, char* argv[])
{
    const int ErrorLevel = RunEngine(argc, argv);
    if (ErrorLevel != 0)
    {
        return ErrorLevel;
    }

    // This code runs in the host executable after Launch's orderly shutdown.
    // Resident/built-in modules remain mapped; every unloadable DLL must be gone.
    const int RemainingModules =
        FModuleManager::Get().GetRemainingNonResidentModuleCount();
    if (RemainingModules != 0)
    {
        std::fprintf(
            stderr,
            "[Telos] Host shutdown left %d non-resident module image(s) mapped.\n",
            RemainingModules
        );
        return 70;
    }

    return 0;
}
#endif
#endif // TELOS_MODULE_BUILTIN
