#include "Platform/PlatformBackend.h"
#include "Platform/SDL/SDLApplication.h"

FPlatformApplication* CreatePlatformApplication()
{
    return CreateSDLApplication();
}