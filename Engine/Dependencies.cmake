include("${CMAKE_SOURCE_DIR}/Templates/Dependencies.cmake")

# Keep third-party defaults deterministic across both dependency providers.
# Engine modules are explicitly SHARED in ModuleTemplate.cmake; individual dependencies are linked
# only by the module that owns their process-wide state (for example, mimalloc by Core).
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
# Disable upstream test targets within Engine's dependency scope without
# forcing a cache value on the configuring project.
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
# Never add RTM's root project: it creates unrelated auxiliary targets and changes global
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

# 10. Rendering dependencies.
#
# LLGL provides the cross-platform GL-family and Metal implementations. NRI
# provides the explicit Vulkan and Direct3D implementations. Both are private
# dependencies of Engine::RHI; neither becomes an Engine module.
# LLGL's upstream project enables CSharp as a project language on MSVC even
# when its C# wrapper is disabled. The language is not used by TelosEngine,
# but CMake still requires a compiler during configure. Reuse the compiler
# supplied by the active Visual Studio installation when present.
if(MSVC AND NOT CMAKE_CSharp_COMPILER)
    # LLGL declares CSharp as a project language on MSVC even with its C#
    # wrapper disabled. Resolve csc.exe from the active Visual Studio instance
    # rather than assuming VSINSTALLDIR is present in every CMake invocation.
    set(_telos_visual_studio_paths)
    if(DEFINED ENV{VSINSTALLDIR} AND NOT "$ENV{VSINSTALLDIR}" STREQUAL "")
        list(APPEND _telos_visual_studio_paths
            "$ENV{VSINSTALLDIR}/MSBuild/Current/Bin/Roslyn"
            "$ENV{VSINSTALLDIR}/MSBuild/Current/Bin")
    endif()

    find_program(_telos_vswhere
        NAMES vswhere.exe
        HINTS "$ENV{ProgramFiles(x86)}/Microsoft Visual Studio/Installer"
    )
    if(_telos_vswhere)
        execute_process(
            COMMAND "${_telos_vswhere}" -latest -products * -requires Microsoft.Component.MSBuild
                -property installationPath
            RESULT_VARIABLE _telos_vswhere_result
            OUTPUT_VARIABLE _telos_visual_studio_installation
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(_telos_vswhere_result EQUAL 0 AND NOT _telos_visual_studio_installation STREQUAL "")
            list(APPEND _telos_visual_studio_paths
                "${_telos_visual_studio_installation}/MSBuild/Current/Bin/Roslyn"
                "${_telos_visual_studio_installation}/MSBuild/Current/Bin")
        endif()
    endif()

    find_program(_telos_csharp_compiler
        NAMES csc.exe
        HINTS ${_telos_visual_studio_paths}
    )
    if(_telos_csharp_compiler)
        set(CMAKE_CSharp_COMPILER "${_telos_csharp_compiler}" CACHE FILEPATH
            "Visual Studio C# compiler required by LLGL's MSVC project declaration")
    else()
        message(FATAL_ERROR
            "[Telos] LLGL declares CSharp as a project language on MSVC, but csc.exe "
            "could not be found. Install the Visual Studio C# build tools or set CMAKE_CSharp_COMPILER.")
    endif()
endif()

function(telos_setup_llgl_dependency NAME SOURCE_DIR BINARY_DIR)
    if(NOT TARGET LLGL)
        message(FATAL_ERROR "[Telos] LLGL source setup did not provide its LLGL target.")
    endif()
    if(NOT TARGET LLGL::LLGL)
        add_library(LLGL::LLGL ALIAS LLGL)
    endif()
endfunction()

function(telos_setup_nri_dependency NAME SOURCE_DIR BINARY_DIR)
    if(NOT TARGET NRI)
        message(FATAL_ERROR "[Telos] NRI source setup did not provide its NRI target.")
    endif()
    if(NOT TARGET NRI::NRI)
        add_library(NRI::NRI ALIAS NRI)
    endif()

    # NRI publishes an unevaluated generator-expression compile definition.
    # The module reflection command consumes target definitions as individual
    # arguments, so preserve the configured feature as a plain interface value.
    # NRI itself retains its private build definitions unchanged.
    set(_nri_interface_definitions "")
    if(NRI_ENABLE_AGILITY_SDK_SUPPORT)
        list(APPEND _nri_interface_definitions NRI_ENABLE_AGILITY_SDK_SUPPORT=1)
    endif()
    set_property(TARGET NRI PROPERTY
        INTERFACE_COMPILE_DEFINITIONS "${_nri_interface_definitions}")
endfunction()

# NRI declares these FetchContent dependencies internally. Populate them here
# first so source builds, package production, and package consumption all use
# Telos's dependency graph. NRI bundles the compiled result into its package.
function(telos_setup_nri_bundled_dependency NAME SOURCE_DIR BINARY_DIR)
    string(MAKE_C_IDENTIFIER "Telos_NRI_${NAME}" _marker_target)
    if(NOT TARGET "${_marker_target}")
        add_library("${_marker_target}" INTERFACE)
    endif()
endfunction()

# NRI v192's pinned source requires CMake 3.30 or newer.
# Resolve its platform dependencies before NRI so its own FetchContent calls
# reuse these exact source directories rather than performing nested downloads.
if(NOT IOS)
    telos_resolve_dependency(vulkan_headers
        VERSION 1.4.371
        SOURCE_GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
        SOURCE_GIT_TAG v1.4.371
        SOURCE_GIT_SHALLOW ON
        SOURCE_SUBDIR telos-dependency-only
        SOURCE_SETUP telos_setup_nri_bundled_dependency
        PACKAGE_BUNDLED_BY NRI
        TARGETS Telos_NRI_vulkan_headers
    )

    telos_resolve_dependency(vma
        VERSION 0f1a757da579831283413295cc7f3b47eb521c77
        SOURCE_GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
        SOURCE_GIT_TAG 0f1a757da579831283413295cc7f3b47eb521c77
        SOURCE_GIT_SHALLOW OFF
        SOURCE_SUBDIR telos-dependency-only
        SOURCE_SETUP telos_setup_nri_bundled_dependency
        PACKAGE_BUNDLED_BY NRI
        TARGETS Telos_NRI_vma
    )
endif()

if(WIN32)
    telos_resolve_dependency(d3d12ma
        VERSION effc7adce42a12b4fec956826baaff19d7e26b19
        SOURCE_GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator.git
        SOURCE_GIT_TAG effc7adce42a12b4fec956826baaff19d7e26b19
        SOURCE_GIT_SHALLOW OFF
        SOURCE_SUBDIR telos-dependency-only
        SOURCE_SETUP telos_setup_nri_bundled_dependency
        PACKAGE_BUNDLED_BY NRI
        TARGETS Telos_NRI_d3d12ma
    )
endif()

telos_resolve_dependency(LLGL
    VERSION 301c10a631b9850ee9a95bed2de8825d06a7aad4
    SOURCE_GIT_REPOSITORY https://github.com/LukasBanana/LLGL.git
    SOURCE_GIT_TAG 301c10a631b9850ee9a95bed2de8825d06a7aad4
    SOURCE_GIT_SHALLOW OFF
    SOURCE_OPTIONS
        LLGL_BUILD_STATIC_LIB=ON
        LLGL_BUILD_TESTS=OFF
        LLGL_BUILD_EXAMPLES=OFF
        LLGL_BUILD_RENDERER_NULL=OFF
        LLGL_BUILD_RENDERER_VULKAN=OFF
        LLGL_BUILD_RENDERER_DIRECT3D11=OFF
        LLGL_BUILD_RENDERER_DIRECT3D12=OFF
    SOURCE_SETUP telos_setup_llgl_dependency
    TARGETS LLGL::LLGL
)

telos_resolve_dependency(NRI
    VERSION 192
    SOURCE_GIT_REPOSITORY https://github.com/NVIDIA-RTX/NRI.git
    SOURCE_GIT_TAG v192
    SOURCE_GIT_SHALLOW ON
    SOURCE_OPTIONS
        NRI_STATIC_LIBRARY=ON
        NRI_ENABLE_DEBUG_NAMES_AND_ANNOTATIONS=ON
        NRI_ENABLE_NONE_SUPPORT=ON
        NRI_ENABLE_VALIDATION_SUPPORT=ON
        NRI_ENABLE_IMGUI_EXTENSION=OFF
        NRI_ENABLE_NVTX_SUPPORT=OFF
        NRI_ENABLE_WGPU_SUPPORT=OFF
        NRI_ENABLE_METAL_SUPPORT=OFF
        NRI_ENABLE_METAL_SHADER_CONVERTER=OFF
        NRI_ENABLE_AMDAGS=OFF
        NRI_ENABLE_NVAPI=OFF
        NRI_ENABLE_AGILITY_SDK_SUPPORT=OFF
        NRI_ENABLE_NGX_SDK=OFF
        NRI_ENABLE_FFX_SDK=OFF
        NRI_ENABLE_XESS_SDK=OFF
        NRI_ENABLE_NIS_SDK=OFF
    SOURCE_SETUP telos_setup_nri_dependency
    TARGETS NRI::NRI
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
        LLGL LLGL_OpenGL LLGL_OpenGLES3 LLGL_Metal LLGL_WebGL
        NRI NRI_Shared NRI_NONE NRI_D3D11 NRI_D3D12 NRI_VK NRI_Validation
        Telos_NRI_vulkan_headers Telos_NRI_vma Telos_NRI_d3d12ma)
    if(TARGET ${_telos_third_party_target})
        set_target_properties(${_telos_third_party_target} PROPERTIES FOLDER "ThirdParty")
    endif()
endforeach()
