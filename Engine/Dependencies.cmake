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

function(telos_setup_eastl_dependency NAME SOURCE_DIR BINARY_DIR)
    set(_eastl_string_view "${SOURCE_DIR}/include/EASTL/string_view.h")
    if(NOT EXISTS "${_eastl_string_view}")
        message(FATAL_ERROR "[Telos] EASTL source is missing include/EASTL/string_view.h.")
    endif()

    # GCC 15 deprecates whitespace between the literal-operator quotes and
    # suffix. Normalize EASTL's five _sv overloads in the fetched dependency
    # so engine translation units do not emit the same upstream warning.
    file(READ "${_eastl_string_view}" _eastl_string_view_content)
    string(REPLACE "operator \"\" _sv" "operator\"\"_sv"
        _eastl_string_view_fixed "${_eastl_string_view_content}")
    if(NOT _eastl_string_view_fixed STREQUAL _eastl_string_view_content)
        file(WRITE "${_eastl_string_view}" "${_eastl_string_view_fixed}")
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
    SOURCE_SETUP telos_setup_eastl_dependency
    TARGETS EASTL
)

# GCC 15 reports a false positive while inlining an atomic field load in this
# pinned mimalloc version. Keep the workaround private to mimalloc's C target.
if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 15
    AND TARGET mimalloc-static)
    target_compile_options(mimalloc-static PRIVATE -Wno-stringop-overflow)
endif()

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
# LLGL provides the OpenGL / OpenGL ES compatibility implementation; NRI
# provides the explicit Vulkan / Direct3D implementation. Both remain private
# third-party dependencies of the existing Engine::RHI module.
#
# LLGL's pinned CMake project declares CSharp unconditionally for MSVC, even
# though TelosEngine disables all managed wrappers and examples. Patch that
# upstream project declaration before it is configured, so Windows builds need
# only the C/C++ toolchain.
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

    # NRI v192's D3D12 rasterizer descriptor is zero-initialized, but its
    # FillRasterizerState() implementation never enables scissor testing.
    # CmdSetScissors() therefore has no effect on D3D12, unlike the Vulkan
    # backend. Keep this correction inside the NRI dependency integration;
    # the engine RHI remains backend-neutral.
    set(_nri_d3d12_pipeline "${SOURCE_DIR}/Source/D3D12/PipelineD3D12.hpp")
    if(EXISTS "${_nri_d3d12_pipeline}")
        file(READ "${_nri_d3d12_pipeline}" _nri_d3d12_pipeline_content)
        set(_nri_scissor_anchor
            "rasterizerDesc.FrontCounterClockwise = (BOOL)r.frontCounterClockwise;")
        set(_nri_scissor_fix
            "rasterizerDesc.FrontCounterClockwise = (BOOL)r.frontCounterClockwise;\\n    rasterizerDesc.ScissorEnable = TRUE;")
        string(FIND "${_nri_d3d12_pipeline_content}" "${_nri_scissor_anchor}" _nri_scissor_anchor_index)
        if(NOT _nri_scissor_anchor_index EQUAL -1)
            string(REPLACE "${_nri_scissor_anchor}" "${_nri_scissor_fix}"
                _nri_d3d12_pipeline_content "${_nri_d3d12_pipeline_content}")
            file(WRITE "${_nri_d3d12_pipeline}" "${_nri_d3d12_pipeline_content}")
            message(STATUS "[Telos] Enabled dynamic scissor testing in NRI's D3D12 rasterizer state.")
        else()
            string(FIND "${_nri_d3d12_pipeline_content}" "rasterizerDesc.ScissorEnable = TRUE;"
                _nri_scissor_fix_index)
            if(_nri_scissor_fix_index EQUAL -1)
                message(FATAL_ERROR
                    "[Telos] The pinned NRI D3D12 rasterizer changed; review the scissor integration patch.")
            endif()
        endif()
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

    # Newer Windows SDK headers ship the opacity-micromap structures but do not
    # define the older alignment macro that NRI v192 uses as its feature guard.
    # Detect the types with the active toolchain instead of relying on SDK version
    # strings, then suppress only NRI's fallback declarations when they exist.
    if(WIN32 AND NRI_ENABLE_D3D12_SUPPORT)
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles([=[
            #include <d3d12.h>
            int main()
            {
                D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC Linkage = {};
                D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY Histogram = {};
                (void)Linkage;
                (void)Histogram;
                return 0;
            }
        ]=] TELOS_NRI_HAS_NATIVE_D3D12_OMM_TYPES)

        if(TELOS_NRI_HAS_NATIVE_D3D12_OMM_TYPES)
            # NRI v192 supplies this alignment value as part of its fallback
            # declaration block. Defining it from the same upstream value
            # suppresses only those fallback structs when the SDK already
            # provides the native OMM types.
            foreach(_nri_target IN ITEMS NRI NRI_D3D12)
                if(TARGET "${_nri_target}")
                    target_compile_definitions("${_nri_target}" PRIVATE
                        D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT=128)
                endif()
            endforeach()
            message(STATUS
                "[Telos] NRI D3D12 uses the native opacity-micromap types from the active Windows SDK.")
        endif()
    endif()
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

# LLGL's pinned top-level project enables CSharp on MSVC even when its
# managed wrapper is disabled. Generate the small source adjustment in the build
# tree so the checked-in engine layout contains no dependency-patch directory.
set(_telos_dependency_patch_dir "${CMAKE_BINARY_DIR}/_telos/dependency-patches")
file(MAKE_DIRECTORY "${_telos_dependency_patch_dir}")
set(_telos_llgl_cxx_only_patch "${_telos_dependency_patch_dir}/llgl-cxx-only.cmake")
file(WRITE "${_telos_llgl_cxx_only_patch}" [==[
if(NOT DEFINED LLGL_SOURCE_DIR OR NOT IS_DIRECTORY "${LLGL_SOURCE_DIR}")
    message(FATAL_ERROR "[Telos] LLGL patch received an invalid source directory: '${LLGL_SOURCE_DIR}'.")
endif()

set(_llgl_cmake "${LLGL_SOURCE_DIR}/CMakeLists.txt")
if(NOT EXISTS "${_llgl_cmake}")
    message(FATAL_ERROR "[Telos] LLGL source is missing its top-level CMakeLists.txt.")
endif()

file(READ "${_llgl_cmake}" _llgl_cmake_content)
set(_unpatched_declaration "project(LLGL LANGUAGES C CXX CSharp)")
set(_patched_declaration "project(LLGL LANGUAGES C CXX)")
string(FIND "${_llgl_cmake_content}" "${_unpatched_declaration}" _unpatched_index)

if(NOT _unpatched_index EQUAL -1)
    string(REPLACE "${_unpatched_declaration}" "${_patched_declaration}"
        _llgl_cmake_content "${_llgl_cmake_content}")
    file(WRITE "${_llgl_cmake}" "${_llgl_cmake_content}")
    message(STATUS "[Telos] Configured LLGL as a C/C++-only dependency.")
else()
    string(FIND "${_llgl_cmake_content}" "${_patched_declaration}" _patched_index)
    if(_patched_index EQUAL -1)
        message(FATAL_ERROR
            "[Telos] The pinned LLGL project language declaration changed. Review its C/C++-only integration.")
    endif()
    message(STATUS "[Telos] LLGL source is already C/C++-only.")
endif()
]==])

# LLGL's OpenGL renderer selection depends on the target platform. Do not force
# OpenGL ES on desktop: the renderer's CMake check then requires EGL/GLESv3 and
# aborts source builds where those mobile libraries are not installed.
if(EMSCRIPTEN)
    set(_telos_llgl_renderer_options
        LLGL_BUILD_RENDERER_OPENGL=OFF
        LLGL_BUILD_RENDERER_OPENGLES3=OFF
        LLGL_BUILD_RENDERER_WEBGL=ON)
elseif(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(_telos_llgl_renderer_options
        LLGL_BUILD_RENDERER_OPENGL=OFF
        LLGL_BUILD_RENDERER_OPENGLES3=ON
        LLGL_BUILD_RENDERER_WEBGL=OFF)
else()
    set(_telos_llgl_renderer_options
        LLGL_BUILD_RENDERER_OPENGL=ON
        LLGL_BUILD_RENDERER_OPENGLES3=OFF
        LLGL_BUILD_RENDERER_WEBGL=OFF)
endif()

telos_resolve_dependency(LLGL
    VERSION 301c10a631b9850ee9a95bed2de8825d06a7aad4
    SOURCE_GIT_REPOSITORY https://github.com/LukasBanana/LLGL.git
    SOURCE_GIT_TAG 301c10a631b9850ee9a95bed2de8825d06a7aad4
    SOURCE_GIT_SHALLOW OFF
    SOURCE_PATCH_COMMAND
        "${CMAKE_COMMAND}"
        "-DLLGL_SOURCE_DIR=<SOURCE_DIR>"
        "-P"
        "${_telos_llgl_cxx_only_patch}"
    SOURCE_OPTIONS
        LLGL_BUILD_STATIC_LIB=ON
        LLGL_BUILD_TESTS=OFF
        LLGL_BUILD_EXAMPLES=OFF
        LLGL_BUILD_WRAPPER_C99=OFF
        LLGL_BUILD_WRAPPER_CSHARP=OFF
        LLGL_BUILD_WRAPPER_GO=OFF
        LLGL_BUILD_RENDERER_NULL=OFF
        LLGL_BUILD_RENDERER_VULKAN=OFF
        LLGL_BUILD_RENDERER_DIRECT3D11=OFF
        LLGL_BUILD_RENDERER_DIRECT3D12=OFF
        # The Compatibility profile's Linux context references MESA/EXT swap
        # interval entry points that its extension declarations omit. The Core
        # profile declares and loads all three GLX variants used by LLGL.
        "LLGL_GL_PROFILES=OpenGL Core"
        ${_telos_llgl_renderer_options}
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

# SPIRV-Cross provides the explicit SPIR-V to desktop GLSL lowering stage.
# Slang's direct GLSL output uses a Vulkan-oriented resource model and is not
# the source format consumed by the planned OpenGL compatibility backend.
telos_resolve_dependency(SPIRV-Cross
    VERSION 00afed5079da75bd8d4ca96f1b8ff2130a96b7f4
    SOURCE_GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
    SOURCE_GIT_TAG 00afed5079da75bd8d4ca96f1b8ff2130a96b7f4
    SOURCE_GIT_SHALLOW OFF
    SOURCE_OPTIONS
        SPIRV_CROSS_STATIC=ON
        SPIRV_CROSS_SHARED=OFF
        SPIRV_CROSS_CLI=OFF
        SPIRV_CROSS_ENABLE_TESTS=OFF
        SPIRV_CROSS_ENABLE_HLSL=OFF
        SPIRV_CROSS_ENABLE_MSL=OFF
        SPIRV_CROSS_ENABLE_CPP=OFF
        SPIRV_CROSS_ENABLE_REFLECT=OFF
    TARGETS spirv-cross-glsl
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
        spirv-cross-core spirv-cross-glsl
        Telos_NRI_vulkan_headers Telos_NRI_vma Telos_NRI_d3d12ma)
    if(TARGET ${_telos_third_party_target})
        set_target_properties(${_telos_third_party_target} PROPERTIES FOLDER "ThirdParty")
    endif()
endforeach()
