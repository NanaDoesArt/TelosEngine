include("${CMAKE_SOURCE_DIR}/Templates/Dependencies.cmake")

# Keep third-party defaults deterministic across both dependency providers.
# Engine modules are explicitly SHARED in ModuleTemplate.cmake; individual dependencies are linked
# only by the module that owns their process-wide state (for example, mimalloc by Core).
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
# Disable upstream test projects only inside the Engine subdirectory. Do not
# mutate the cache: BUILD_TESTING also controls the sibling Telos Tests project.
set(BUILD_TESTING OFF)

# Dependency adapters create any public target that an upstream source project does not provide.
# They are declaration-side integration; acquisition and target validation stay generic.

function(telos_setup_rtm_dependency NAME SOURCE_DIR BINARY_DIR)
    if(NOT TARGET RTM)
        add_library(RTM INTERFACE)
        add_library(RTM::RTM ALIAS RTM)
        target_include_directories(RTM SYSTEM INTERFACE "${SOURCE_DIR}/includes")
        target_compile_features(RTM INTERFACE cxx_std_20)
    endif()
endfunction()

function(telos_setup_thread_pool_dependency NAME SOURCE_DIR BINARY_DIR)
    find_package(Threads REQUIRED)
    if(NOT TARGET BS_thread_pool)
        add_library(BS_thread_pool INTERFACE)
        target_include_directories(BS_thread_pool INTERFACE "${SOURCE_DIR}/include")
        target_compile_features(BS_thread_pool INTERFACE cxx_std_17)
        target_link_libraries(BS_thread_pool INTERFACE Threads::Threads)
    endif()
endfunction()

function(telos_setup_freetype_dependency NAME SOURCE_DIR BINARY_DIR)
    if(NOT TARGET Freetype::Freetype)
        if(NOT TARGET freetype)
            message(FATAL_ERROR "[Telos] FreeType source setup expected upstream target 'freetype'.")
        endif()
        add_library(Freetype::Freetype INTERFACE IMPORTED GLOBAL)
        set_property(TARGET Freetype::Freetype PROPERTY
            INTERFACE_LINK_LIBRARIES freetype)
    endif()
endfunction()

# 1. Memory allocator (microsoft/mimalloc).
telos_resolve_dependency(mimalloc
    VERSION 2.1.7
    SOURCE_GIT_REPOSITORY https://github.com/microsoft/mimalloc.git
    SOURCE_GIT_TAG v2.1.7
    SOURCE_OPTIONS
        MI_BUILD_SHARED=OFF
        MI_BUILD_TESTS=OFF
        MI_BUILD_OBJECT=OFF
        MI_OVERRIDE=OFF
        MI_INSTALL_TOPLEVEL=ON
    TARGETS mimalloc-static
)

# 2. EASTL's required header foundation (electronicarts/EABase).
# EASTL pins EABase internally through FetchContent. Resolve that dependency
# first so it participates in the same provider graph and is not fetched behind
# the resolver's back.
telos_resolve_dependency(EABase
    VERSION 123363eb82e132c0181ac53e43226d8ee76dea12
    SOURCE_GIT_REPOSITORY https://github.com/electronicarts/EABase.git
    SOURCE_GIT_TAG 123363eb82e132c0181ac53e43226d8ee76dea12
    SOURCE_GIT_SHALLOW OFF
    SOURCE_GIT_SUBMODULES
    PACKAGE_BUNDLED_BY EASTL
    TARGETS EABase
)

# 3. Game engine containers (electronicarts/EASTL).
telos_resolve_dependency(EASTL
    VERSION 3.21.23
    SOURCE_GIT_REPOSITORY https://github.com/electronicarts/EASTL.git
    SOURCE_GIT_TAG 3.21.23
    SOURCE_OPTIONS
        EASTL_BUILD_TESTS=OFF
        EASTL_BUILD_BENCHMARK=OFF
    TARGETS EASTL
)

# 4. Fast thread-safe logging (gabime/spdlog).
telos_resolve_dependency(spdlog
    VERSION 1.15.0
    SOURCE_GIT_REPOSITORY https://github.com/gabime/spdlog.git
    SOURCE_GIT_TAG v1.15.0
    SOURCE_OPTIONS
        SPDLOG_BUILD_EXAMPLE=OFF
        SPDLOG_BUILD_TESTS=OFF
        SPDLOG_FMT_EXTERNAL=OFF
        SPDLOG_INSTALL=ON
    TARGETS spdlog
)

# 5. Header-only C++ thread pool (bshoshany/thread-pool).
# Upstream's source is consumed through our small interface adapter.
telos_resolve_dependency(thread_pool
    VERSION 4.1.0
    SOURCE_GIT_REPOSITORY https://github.com/bshoshany/thread-pool.git
    SOURCE_GIT_TAG v4.1.0
    SOURCE_SETUP telos_setup_thread_pool_dependency
    TARGETS BS_thread_pool
)

# 6. SDL windowing and input (libsdl-org/SDL).
# SDL is statically linked by the platform layer and its upstream install rules stay disabled.
telos_resolve_dependency(SDL3
    VERSION 3.4.20
    SOURCE_GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    SOURCE_GIT_TAG release-3.4.20
    SOURCE_OPTIONS
        SDL_SHARED=OFF
        SDL_STATIC=ON
        SDL_TESTS=OFF
        SDL_TEST_LIBRARY=OFF
        SDL_EXAMPLES=OFF
        SDL_INSTALL=OFF
    TARGETS SDL3::SDL3
)

# 7. Realtime math (nfrechette/rtm), header-only.
# Never add RTM's root project: it builds its own tests/benchmarks and changes global
# CMake settings. This source subdirectory intentionally has no CMakeLists.txt.
telos_resolve_dependency(rtm
    VERSION 2.4.0
    SOURCE_GIT_REPOSITORY https://github.com/nfrechette/rtm.git
    SOURCE_GIT_TAG v2.4.0
    SOURCE_SUBDIR cmake/no-consumer-build
    SOURCE_SETUP telos_setup_rtm_dependency
    TARGETS RTM::RTM
)

# 8. FreeType must be configured and its compatibility target established before RmlUi.
telos_resolve_dependency(freetype
    VERSION 2.14.3
    SOURCE_GIT_REPOSITORY https://github.com/freetype/freetype.git
    SOURCE_GIT_TAG VER-2-14-3
    SOURCE_OPTIONS
        FT_DISABLE_ZLIB=ON
        FT_DISABLE_BZIP2=ON
        FT_DISABLE_PNG=ON
        FT_DISABLE_HARFBUZZ=ON
        FT_DISABLE_BROTLI=ON
    SOURCE_SETUP telos_setup_freetype_dependency
    TARGETS Freetype::Freetype
)

# 9. UI (mikke89/RmlUi). Its configuration requires Freetype::Freetype above.
telos_resolve_dependency(RmlUi
    VERSION 6.3
    SOURCE_GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
    SOURCE_GIT_TAG 6.3
    SOURCE_OPTIONS
        RMLUI_SAMPLES=OFF
        RMLUI_FONT_ENGINE=freetype
        RMLUI_TESTS=OFF
    TARGETS RmlUi::Core
)

# 10. Rendering (bkaradzic/bgfx.cmake, including bgfx, bx, bimg and shaderc).
# Keep the pinned release archive and hash: the release tarball contains the submodule sources
# and avoids bgfx.cmake's git-history version detection and a heavyweight recursive clone.
if(UNIX AND NOT APPLE)
    find_library(TELOS_WAYLAND_EGL_LIBRARY wayland-egl)
    if(NOT TELOS_WAYLAND_EGL_LIBRARY)
        set(BGFX_WITH_WAYLAND OFF CACHE BOOL "" FORCE)
    endif()
endif()

telos_resolve_dependency(bgfx
    VERSION 1.168.9637-616
    SOURCE_URL https://github.com/bkaradzic/bgfx.cmake/releases/download/v1.168.9637-616/bgfx.cmake.v1.168.9637-616.tar.gz
    SOURCE_URL_SHA256 5e1b548ec5616e5898ad97614da33bb233ed6d9674d13834f4098e434301899a
    SOURCE_OPTIONS
        BGFX_BUILD_EXAMPLES=OFF
        BGFX_BUILD_TESTS=OFF
        BGFX_BUILD_TOOLS=ON
        BGFX_INSTALL=OFF
        BGFX_CUSTOM_TARGETS=OFF
        BGFX_LIBRARY_TYPE=STATIC
    TARGETS bgfx
)


# Package install rules are enabled only by the dependency distribution pipeline.
option(TELOS_BUILD_DEPENDENCY_PACKAGES
    "Enable install rules for producing Engine dependency packages" OFF)
if(TELOS_BUILD_DEPENDENCY_PACKAGES)
    include("${CMAKE_CURRENT_LIST_DIR}/DependencyPackages.cmake")
endif()

telos_validate_dependency_packages()

# Keep third-party targets out of IDE project trees. Package providers expose the same
# public link targets; source-only auxiliary targets are grouped when present.
foreach(_telos_third_party_target
        SDL3-static
        RTM BS_thread_pool
        freetype
        rmlui_core rmlui_debugger
        bgfx bx bimg bimg_decode bimg_encode tint l-smash example-common geometryv texturev
        shaderc texturec geometryc bin2c glslang spirv-cross spirv-opt)
    if(TARGET ${_telos_third_party_target})
        set_target_properties(${_telos_third_party_target} PROPERTIES FOLDER "ThirdParty")
    endif()
endforeach()
