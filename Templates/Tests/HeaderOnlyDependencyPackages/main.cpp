#include <rtm/vector4f.h>
#include <BS_thread_pool.hpp>
#include <SDL3/SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <RmlUi/Core.h>
#include <bgfx/bgfx.h>
#include <bx/bx.h>
#include <bimg/bimg.h>

using BgfxGetRendererType = decltype(&bgfx::getRendererType);
BgfxGetRendererType volatile g_bgfx_get_renderer_type = &bgfx::getRendererType;

static_assert(BS_THREAD_POOL_VERSION_MAJOR == 4);

int main()
{
    BS::thread_pool pool(1);
    auto result = pool.submit_task([] { return 7; });

    const int sdl_version = SDL_GetVersion();

    FT_Library freetype_library = nullptr;
    if (FT_Init_FreeType(&freetype_library) != 0)
        return 1;
    FT_Done_FreeType(freetype_library);

    if (!Rml::Initialise())
        return 2;
    const bool rml_version_available = !Rml::GetVersion().empty();
    Rml::Shutdown();

    return result.get() == 7 && sdl_version >= SDL_VERSION &&
        rml_version_available && g_bgfx_get_renderer_type != nullptr ? 0 : 1;
}
