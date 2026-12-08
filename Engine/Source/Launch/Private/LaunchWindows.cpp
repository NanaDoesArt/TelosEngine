#include "Launch.h"
#include "LaunchEngineLoop.h"
#include "Modules/ModuleManager.h"

#if defined(_WIN32)
    #include <Windows.h>
    #include <cstdio>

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

int main(int argc, char* argv[])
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
        GEngineLoop.Run();
    }

    GEngineLoop.Shutdown();

    // This check runs from the executable entry point, after Launch has returned
    // from its engine loop and outside any unloadable module image.
    const int RemainingModules =
        FModuleManager::Get().GetRemainingNonResidentModuleCount();
    if (RemainingModules != 0)
    {
        std::fprintf(
            stderr,
            "[Telos] Host shutdown left %d non-resident module image(s) mapped.\n",
            RemainingModules
        );
        ErrorLevel = ErrorLevel == 0 ? 70 : ErrorLevel;
    }

#if defined(_WIN32)
    SetConsoleCtrlHandler(ConsoleInterruptHandler, FALSE);
#endif

    return ErrorLevel;
}
