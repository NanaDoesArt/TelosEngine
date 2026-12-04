#include "Launch.h"
#include "LaunchEngineLoop.h"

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

extern "C" Launch_API int EngineMain(int argc, char* argv[])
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

#if defined(_WIN32)
    SetConsoleCtrlHandler(ConsoleInterruptHandler, FALSE);
#endif

    return ErrorLevel;
}
