#include <rtm/vector4f.h>
#include <BS_thread_pool.hpp>
#include <SDL3/SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H

static_assert(BS_THREAD_POOL_VERSION_MAJOR == 4);

int main()
{
    BS::thread_pool pool(1);
    auto result = pool.submit_task([] { return 7; });

    SDL_version sdl_version{};
    SDL_GetVersion(&sdl_version);

    FT_Library freetype_library = nullptr;
    if (FT_Init_FreeType(&freetype_library) != 0)
        return 1;
    FT_Done_FreeType(freetype_library);

    return result.get() == 7 && sdl_version.major == 3 ? 0 : 1;
}
