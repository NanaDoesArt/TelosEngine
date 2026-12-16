include(FetchContent)

# RmlUi's CMake defaults BUILD_SHARED_LIBS to ON, and FreeType follows the same standard option,
# so it is pinned here before any dependency is configured to keep a single answer for the whole tree.
# Engine modules are explicitly SHARED in ModuleTemplate.cmake; individual dependencies are linked
# only by the module that owns their process-wide state (for example, mimalloc by Core).
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

# 1. Memory Allocator (microsoft/mimalloc)
set(MI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
set(MI_OVERRIDE OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        mimalloc
        GIT_REPOSITORY https://github.com/microsoft/mimalloc.git
        GIT_TAG v2.1.7
        GIT_SHALLOW ON
)

# 2. Game Engine Containers & Smart Pointers (electronicarts/EASTL)
set(EASTL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(EASTL_BUILD_BENCHMARK OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        EASTL
        GIT_REPOSITORY https://github.com/electronicarts/EASTL.git
        GIT_TAG 3.21.23
        GIT_SHALLOW ON
)

# 3. Fast Thread-Safe Logging (gabime/spdlog)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SPDLOG_FMT_EXTERNAL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        spdlog
        GIT_REPOSITORY https://github.com/gabime/spdlog.git
        GIT_TAG v1.15.0
        GIT_SHALLOW ON
)

# 4. Lightweight C++20 Thread Pool (bshoshany/thread-pool)
FetchContent_Declare(
        thread_pool
        GIT_REPOSITORY https://github.com/bshoshany/thread-pool.git
        GIT_TAG v4.1.0
        GIT_SHALLOW ON
)

# 5. Windowing & Input (libsdl-org/SDL)
#
# The window carries no graphics context: SDL is used as a bare OS window, and bgfx (below) is handed the
# native window handle and owns its own device and swapchain. SDL is linked statically, so it must be linked
# by exactly one module (the platform layer); a second module linking it would get its own copy of SDL's
# global state.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.20
        GIT_SHALLOW ON
)

# 6. Realtime Math (nfrechette/rtm) - header only.
#
# RTM is NOT a CMake package and must not be add_subdirectory()'d:
#   - its root CMakeLists.txt is the project that builds RTM's own tests and benchmarks,
#     calls enable_testing(), and force-overrides CMAKE_CONFIGURATION_TYPES globally;
#   - it declares cmake_minimum_required(VERSION 3.2...3.25), which CMake 4 refuses
#     because compatibility with versions below 3.5 was removed.
#
# SOURCE_SUBDIR names a directory that has no CMakeLists.txt, so FetchContent downloads
# the headers and never runs that build. (This is the supported replacement for the
# deprecated single-argument FetchContent_Populate(rtm), which errors once
# cmake_minimum_required reaches 3.30 / policy CMP0169 becomes NEW.)
FetchContent_Declare(
        rtm
        GIT_REPOSITORY https://github.com/nfrechette/rtm.git
        GIT_TAG v2.4.0
        GIT_SHALLOW ON
        SOURCE_SUBDIR "cmake/no-consumer-build"
)

# 7. Font Rasterization (freetype/freetype) - RmlUi's font engine.
#
# RmlUi looks FreeType up with find_package() and then only checks that the Freetype::Freetype target
# exists, so the fetched copy is handed over by defining that target before RmlUi is configured (below).
# The optional codecs are disabled so the result does not depend on which libraries happen to be
# installed on the build machine.
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)

FetchContent_Declare(
        freetype
        GIT_REPOSITORY https://github.com/freetype/freetype.git
        GIT_TAG VER-2-14-3
        GIT_SHALLOW ON
)

# 8. UI (mikke89/RmlUi)
#
# Only the core library and the debugger are built. RmlUi's bundled backends (RmlUi/Backends) are samples
# meant to be copied and adapted, not linked, so no RMLUI_BACKEND is selected: the platform half (system
# interface, input) belongs to the window layer and the render interface to the renderer.
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        RmlUi
        GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
        GIT_TAG 6.3
        GIT_SHALLOW ON
)

# 9. Rendering (bkaradzic/bgfx.cmake, which carries bgfx, bx and bimg)
#
# Fetched as the project's release tarball, not with git: bgfx.cmake derives its version number by counting
# git commits, which fails on a shallow clone and makes a full clone (with three submodules) heavy. The
# tarball already contains the submodule sources and is pinned by hash. It is about 130 MB, downloaded once.
#
# BGFX_BUILD_TOOLS stays ON so shaderc is built for compiling shaders; it makes the first build noticeably
# longer, so turn it off if you compile shaders another way. Examples, tests and install rules are off.
#
# Wayland support is only enabled when its development library can be linked. Runtime packages often
# install libwayland-egl.so.1 without the unversioned linker name, which would make bgfx's static archive
# fail at final link. On such machines bgfx falls back to its X11 context (XWayland when needed).
if(UNIX AND NOT APPLE)
    find_library(TELOS_WAYLAND_EGL_LIBRARY wayland-egl)
    if(NOT TELOS_WAYLAND_EGL_LIBRARY)
        set(BGFX_WITH_WAYLAND OFF CACHE BOOL "" FORCE)
    endif()
endif()

set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)
set(BGFX_LIBRARY_TYPE "STATIC" CACHE STRING "" FORCE)

# CMake 3.24+ wants the extraction timestamp behaviour stated for URL downloads (policy CMP0135); older
# versions do not know the option, so it is only passed where it exists.
set(TELOS_URL_TIMESTAMP_ARG "")
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
    set(TELOS_URL_TIMESTAMP_ARG DOWNLOAD_EXTRACT_TIMESTAMP ON)
endif()

FetchContent_Declare(
        bgfx
        URL https://github.com/bkaradzic/bgfx.cmake/releases/download/v1.168.9637-616/bgfx.cmake.v1.168.9637-616.tar.gz
        URL_HASH SHA256=5e1b548ec5616e5898ad97614da33bb233ed6d9674d13834f4098e434301899a
        ${TELOS_URL_TIMESTAMP_ARG}
)

FetchContent_MakeAvailable(mimalloc EASTL spdlog thread_pool SDL3 rtm freetype)

# Hand the fetched FreeType to RmlUi, which expects the Freetype::Freetype target a find_package() would define.
if(NOT TARGET Freetype::Freetype)
    add_library(Freetype::Freetype ALIAS freetype)
endif()

FetchContent_MakeAvailable(RmlUi bgfx)

# Group the third-party targets so they stay out of the way in IDE project trees. A target that a given
# platform or option set does not create is skipped.
foreach(_telos_third_party_target
        SDL3-static
        freetype
        rmlui_core rmlui_debugger
        bgfx bx bimg bimg_decode bimg_encode tint l-smash example-common geometryv texturev
        shaderc texturec geometryc bin2c glslang spirv-cross spirv-opt)
    if(TARGET ${_telos_third_party_target})
        set_target_properties(${_telos_third_party_target} PROPERTIES FOLDER "ThirdParty")
    endif()
endforeach()

# RTM is header-only: one INTERFACE target, no artifact to link.
#
# SYSTEM: third-party headers are not held to the engine's warning level.
# cxx_std_20: RTM picks its std::bit_cast path under C++20, which is what the engine uses.
add_library(RTM INTERFACE)
add_library(RTM::RTM ALIAS RTM)

target_include_directories(RTM SYSTEM INTERFACE
        "${rtm_SOURCE_DIR}/includes"
)
target_compile_features(RTM INTERFACE cxx_std_20)

add_library(BS_thread_pool INTERFACE)
target_include_directories(BS_thread_pool INTERFACE "${thread_pool_SOURCE_DIR}/include")