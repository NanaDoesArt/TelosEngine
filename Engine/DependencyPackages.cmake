# Record the exact toolchain used to build compiled dependency archives.
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/_telos")
file(WRITE "${CMAKE_BINARY_DIR}/_telos/DependencyPackageToolchain.cmake"
    "set(TELOS_PACKAGE_PLATFORM [==[${CMAKE_SYSTEM_NAME}]==])\n"
    "set(TELOS_PACKAGE_ARCHITECTURE [==[${CMAKE_SYSTEM_PROCESSOR}]==])\n"
    "set(TELOS_PACKAGE_COMPILER_ABI [==[${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}]==])\n"
    "set(TELOS_PACKAGE_CONFIGURATION [==[Any]==])\n")

# Engine-owned dependency package recipes.
#
# This file is included only when explicitly producing dependency packages.
# Keep upstream-specific target names and public header locations here rather
# than teaching the generic workspace or package producer about mimalloc.
include("${CMAKE_SOURCE_DIR}/Templates/DependencyPackageProducer.cmake")

if(NOT TARGET mimalloc-static)
    message(FATAL_ERROR "[Telos Package] mimalloc package recipe requires the resolved mimalloc-static target.")
endif()
if(NOT mimalloc_SOURCE_DIR OR NOT IS_DIRECTORY "${mimalloc_SOURCE_DIR}/include")
    message(FATAL_ERROR "[Telos Package] Could not locate the pinned mimalloc public include directory.")
endif()

telos_install_dependency_package(mimalloc
    VERSION 2.1.7
    TARGETS mimalloc-static
    INCLUDE_DIRECTORIES "${mimalloc_SOURCE_DIR}/include"
    COMPONENT MimallocPackage
)

# EASTL's exported target links EABase. Package both targets and their headers
# together so the resulting archive has no hidden FetchContent dependency.
if(NOT TARGET EASTL OR NOT TARGET EABase)
    message(FATAL_ERROR "[Telos Package] EASTL package recipe requires EASTL and EABase targets.")
endif()
if(NOT EASTL_SOURCE_DIR OR NOT EABase_SOURCE_DIR)
    message(FATAL_ERROR "[Telos Package] Could not locate the pinned EASTL/EABase source directories.")
endif()

# Upstream exposes build-tree include paths directly. Normalize those target
# interfaces for the relocatable install export without changing build usage.
set_property(TARGET EASTL PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${EASTL_SOURCE_DIR}/include>;$<INSTALL_INTERFACE:include>")
set_property(TARGET EABase PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${EABase_SOURCE_DIR}/include/Common>;$<INSTALL_INTERFACE:include>")

telos_install_dependency_package(EASTL
    VERSION 3.21.23
    TARGETS EASTL EABase
    INCLUDE_DIRECTORIES
        "${EASTL_SOURCE_DIR}/include"
        "${EABase_SOURCE_DIR}/include/Common"
    COMPONENT EASTLPackage
)

if(MSVC)
    install(FILES "${EASTL_SOURCE_DIR}/doc/EASTL.natvis"
        DESTINATION doc
        COMPONENT EASTLPackage)
endif()

# SDL3 exports a separate public header interface target. Its revision header
# is generated in the build tree and must be staged alongside the source headers.
if(NOT TARGET SDL3-static OR NOT TARGET SDL3_Headers OR
   NOT SDL3_SOURCE_DIR OR NOT SDL3_BINARY_DIR OR
   NOT IS_DIRECTORY "${SDL3_BINARY_DIR}/include-revision/SDL3")
    message(FATAL_ERROR "[Telos Package] SDL3 package recipe requires the static target, header interface, and generated revision headers.")
endif()
set_property(TARGET SDL3_Headers PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${SDL3_BINARY_DIR}/include-revision>;$<BUILD_INTERFACE:${SDL3_SOURCE_DIR}/include>;$<INSTALL_INTERFACE:include>")

# Keep the package public surface limited to SDL3 headers, excluding test
# headers and build-config templates from the upstream source include tree.
set(_sdl3_package_include_dir
    "${CMAKE_CURRENT_BINARY_DIR}/dependency-package-staging/SDL3/include")
file(MAKE_DIRECTORY "${_sdl3_package_include_dir}/SDL3")
file(COPY "${SDL3_SOURCE_DIR}/include/SDL3/"
    DESTINATION "${_sdl3_package_include_dir}/SDL3"
    PATTERN "SDL_test*.h" EXCLUDE)
file(COPY "${SDL3_BINARY_DIR}/include-revision/SDL3/SDL_revision.h"
    DESTINATION "${_sdl3_package_include_dir}/SDL3")

telos_install_dependency_package(SDL3
    VERSION 3.4.20
    NAMESPACE SDL3::
    TARGETS SDL3-static SDL3_Headers
    INCLUDE_DIRECTORIES "${_sdl3_package_include_dir}"
    ALIASES SDL3::SDL3=SDL3-static
    COMPONENT SDL3Package
)

# FreeType generates ftconfig.h and ftoption.h during configuration. Stage
# the generated include tree after the upstream public headers so these
# configured headers replace their source templates at the same relative path.
if(NOT TARGET freetype OR NOT freetype_SOURCE_DIR OR NOT freetype_BINARY_DIR OR
   NOT IS_DIRECTORY "${freetype_SOURCE_DIR}/include" OR
   NOT IS_DIRECTORY "${freetype_BINARY_DIR}/include/freetype/config")
    message(FATAL_ERROR "[Telos Package] FreeType package recipe requires the library and generated configuration headers.")
endif()
set_property(TARGET freetype PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${freetype_BINARY_DIR}/include>;$<BUILD_INTERFACE:${freetype_SOURCE_DIR}/include>;$<INSTALL_INTERFACE:include/freetype2>")

# Mirror FreeType's public header installation layout without its private
# internal headers. Use the configured ftconfig.h and ftoption.h generated
# for this exact source build rather than the source-tree defaults.
set(_freetype_package_include_dir
    "${CMAKE_CURRENT_BINARY_DIR}/dependency-package-staging/freetype/include")
file(MAKE_DIRECTORY "${_freetype_package_include_dir}")
file(COPY "${freetype_SOURCE_DIR}/include/"
    DESTINATION "${_freetype_package_include_dir}"
    PATTERN "internal" EXCLUDE
    PATTERN "ftconfig.h" EXCLUDE
    PATTERN "ftoption.h" EXCLUDE)
file(COPY
    "${freetype_BINARY_DIR}/include/freetype/config/ftconfig.h"
    "${freetype_BINARY_DIR}/include/freetype/config/ftoption.h"
    DESTINATION "${_freetype_package_include_dir}/freetype/config")

telos_install_dependency_package(freetype
    VERSION 2.14.3
    PACKAGE_CONFIG_NAME Freetype
    TARGETS freetype
    INCLUDE_DIRECTORIES "${_freetype_package_include_dir}"
    INCLUDE_DESTINATION include/freetype2
    ALIASES Freetype::Freetype=freetype
    COMPONENT FreeTypePackage
)

# RmlUi's core archive privately links FreeType. Keep that dependency
# external to the RmlUi archive and resolve its conventional config package
# from the package prefix already loaded by the generic dependency resolver.
if(NOT TARGET rmlui_core OR NOT RmlUi_SOURCE_DIR OR
   NOT IS_DIRECTORY "${RmlUi_SOURCE_DIR}/Include/RmlUi")
    message(FATAL_ERROR "[Telos Package] RmlUi package recipe requires rmlui_core and its public headers.")
endif()
set_property(TARGET rmlui_core PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${RmlUi_SOURCE_DIR}/Include>;$<INSTALL_INTERFACE:include>")

telos_install_dependency_package(RmlUi
    VERSION 6.3
    NAMESPACE RmlUi::
    TARGETS rmlui_core
    INCLUDE_DIRECTORIES "${RmlUi_SOURCE_DIR}/Include"
    FIND_CONFIG_DEPENDENCIES Freetype
    COMPONENT RmlUiPackage
)

# LLGL is configured as a static library. Export its core API and every
# platform renderer target enabled by the central dependency declaration.
if(NOT TARGET LLGL OR NOT LLGL_SOURCE_DIR OR
   NOT IS_DIRECTORY "${LLGL_SOURCE_DIR}/include")
    message(FATAL_ERROR "[Telos Package] LLGL package recipe requires the resolved LLGL target and public headers.")
endif()

set(_llgl_package_targets LLGL)
foreach(_target IN ITEMS
        LLGL_OpenGL LLGL_OpenGLES3 LLGL_Metal LLGL_WebGL
        LLGL_Vulkan LLGL_Direct3D11 LLGL_Direct3D12 LLGL_DXCommon
        LLGL_OpenGLCore LLGL_OpenGLCompat LLGL_Null android_native_app_glue)
    if(TARGET "${_target}")
        list(APPEND _llgl_package_targets "${_target}")
    endif()
endforeach()

telos_install_dependency_package(LLGL
    VERSION 301c10a631b9850ee9a95bed2de8825d06a7aad4
    TARGETS ${_llgl_package_targets}
    INCLUDE_DIRECTORIES "${LLGL_SOURCE_DIR}/include"
    ALIASES LLGL::LLGL=LLGL
    COMPONENT LLGLPackage
)

# NRI is also built statically. Its umbrella target links the configured API
# implementations; export that complete closure so package consumers do not
# need NRI's private FetchContent sources.
if(NOT TARGET NRI OR NOT TARGET NRI_Shared OR NOT NRI_SOURCE_DIR OR
   NOT IS_DIRECTORY "${NRI_SOURCE_DIR}/Include")
    message(FATAL_ERROR "[Telos Package] NRI package recipe requires the resolved NRI and shared targets.")
endif()

set_property(TARGET NRI PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${NRI_SOURCE_DIR}/Include>;$<INSTALL_INTERFACE:include>")
set_property(TARGET NRI_Shared PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${NRI_SOURCE_DIR}/Include>;$<BUILD_INTERFACE:${NRI_SOURCE_DIR}/Source/Shared>;$<INSTALL_INTERFACE:include>")

set(_nri_package_targets NRI NRI_Shared)
foreach(_target IN ITEMS
        NRI_NONE NRI_D3D11 NRI_D3D12 NRI_VK NRI_WGPU NRI_Metal NRI_Validation)
    if(TARGET "${_target}")
        list(APPEND _nri_package_targets "${_target}")
    endif()
endforeach()

# These interface markers represent NRI's source-only SDK dependencies in
# the package manifest. Their compiled code is already contained by NRI.
foreach(_target IN ITEMS
        Telos_NRI_vulkan_headers Telos_NRI_vma Telos_NRI_d3d12ma)
    if(NOT TARGET "${_target}")
        add_library("${_target}" INTERFACE)
    endif()
    list(APPEND _nri_package_targets "${_target}")
endforeach()

set(_nri_package_find_dependencies "")
if(UNIX AND NOT APPLE AND NRI_ENABLE_XLIB_SUPPORT)
    list(APPEND _nri_package_find_dependencies X11)
endif()

telos_install_dependency_package(NRI
    VERSION 192
    TARGETS ${_nri_package_targets}
    INCLUDE_DIRECTORIES "${NRI_SOURCE_DIR}/Include"
    ALIASES NRI::NRI=NRI
    FIND_DEPENDENCIES ${_nri_package_find_dependencies}
    COMPONENT NRIPackage
)

# RTM is header-only. Export the adapter target and preserve its SYSTEM
# include semantics so consumers receive the same diagnostics behavior.
if(NOT TARGET RTM OR NOT rtm_SOURCE_DIR OR
   NOT IS_DIRECTORY "${rtm_SOURCE_DIR}/includes/rtm")
    message(FATAL_ERROR "[Telos Package] RTM package recipe requires the resolved RTM adapter and public headers.")
endif()
set(_rtm_include_interface
    "$<BUILD_INTERFACE:${rtm_SOURCE_DIR}/includes>;$<INSTALL_INTERFACE:include>")
set_property(TARGET RTM PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "${_rtm_include_interface}")
set_property(TARGET RTM PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
    "${_rtm_include_interface}")

telos_install_dependency_package(rtm
    VERSION 2.4.0
    TARGETS RTM
    INCLUDE_DIRECTORIES "${rtm_SOURCE_DIR}/includes"
    ALIASES RTM::RTM=RTM
    COMPONENT RTMPackage
    PORTABLE
)

# BS.thread_pool is header-only and links the platform thread abstraction.
if(NOT TARGET BS_thread_pool OR NOT thread_pool_SOURCE_DIR OR
   NOT IS_DIRECTORY "${thread_pool_SOURCE_DIR}/include")
    message(FATAL_ERROR "[Telos Package] thread_pool package recipe requires the resolved adapter and public headers.")
endif()
set_property(TARGET BS_thread_pool PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${thread_pool_SOURCE_DIR}/include>;$<INSTALL_INTERFACE:include>")

telos_install_dependency_package(thread_pool
    VERSION 4.1.0
    TARGETS BS_thread_pool
    INCLUDE_DIRECTORIES "${thread_pool_SOURCE_DIR}/include"
    FIND_DEPENDENCIES Threads
    COMPONENT ThreadPoolPackage
    PORTABLE
)

# spdlog has a public dependency on Threads::Threads. The generic producer
# emits that find_package prerequisite before loading the exported target file.
if(NOT TARGET spdlog OR NOT spdlog_SOURCE_DIR)
    message(FATAL_ERROR "[Telos Package] spdlog package recipe requires the resolved spdlog target and source directory.")
endif()
set_property(TARGET spdlog PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${spdlog_SOURCE_DIR}/include>;$<INSTALL_INTERFACE:include>")

telos_install_dependency_package(spdlog
    VERSION 1.15.0
    TARGETS spdlog
    INCLUDE_DIRECTORIES "${spdlog_SOURCE_DIR}/include"
    ALIASES spdlog::spdlog=spdlog
    FIND_DEPENDENCIES Threads
    COMPONENT spdlogPackage
)
