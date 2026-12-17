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

# BGFX's static archive privately links bx and bimg. Export the complete
# in-package closure and mirror the upstream public include layout, including
# bx's platform compatibility headers and the shader include scripts.
if(NOT TARGET bgfx OR NOT TARGET bx OR NOT TARGET bimg OR
   NOT bgfx_SOURCE_DIR OR NOT IS_DIRECTORY "${bgfx_SOURCE_DIR}")
    message(FATAL_ERROR
        "[Telos Package] BGFX package recipe requires the resolved bgfx/bx/bimg targets and source archive.")
endif()

# The pinned bgfx.cmake release archive contains its bx, bimg, and bgfx
# source directories side by side. Derive these paths from the resolver's
# public source-directory contract rather than relying on variables scoped
# privately inside the upstream subdirectory.
set(_bgfx_source_dir "${bgfx_SOURCE_DIR}/bgfx")
set(_bx_source_dir "${bgfx_SOURCE_DIR}/bx")
set(_bimg_source_dir "${bgfx_SOURCE_DIR}/bimg")
if(MINGW)
    set(_bgfx_bx_compat_platform mingw)
elseif(WIN32)
    set(_bgfx_bx_compat_platform msvc)
elseif(APPLE)
    set(_bgfx_bx_compat_platform osx)
elseif(UNIX)
    set(_bgfx_bx_compat_platform linux)
else()
    message(FATAL_ERROR "[Telos Package] Unsupported BGFX BX compatibility platform.")
endif()

if(NOT IS_DIRECTORY "${_bgfx_source_dir}/include/bgfx" OR
   NOT IS_DIRECTORY "${_bx_source_dir}/include/bx" OR
   NOT IS_DIRECTORY "${_bimg_source_dir}/include/bimg" OR
   NOT IS_DIRECTORY "${_bx_source_dir}/include/compat/${_bgfx_bx_compat_platform}" OR
   NOT EXISTS "${_bgfx_source_dir}/src/bgfx_shader.sh" OR
   NOT EXISTS "${_bgfx_source_dir}/src/bgfx_compute.sh")
    message(FATAL_ERROR
        "[Telos Package] BGFX package source archive is missing public headers, platform compatibility headers, "
        "or shader include scripts.")
endif()

set(_bgfx_package_include_dir
    "${CMAKE_CURRENT_BINARY_DIR}/dependency-package-staging/bgfx/include")
file(REMOVE_RECURSE "${_bgfx_package_include_dir}")
file(MAKE_DIRECTORY "${_bgfx_package_include_dir}")

file(COPY "${_bgfx_source_dir}/include/bgfx"
    DESTINATION "${_bgfx_package_include_dir}")
file(COPY
    "${_bgfx_source_dir}/src/bgfx_shader.sh"
    "${_bgfx_source_dir}/src/bgfx_compute.sh"
    DESTINATION "${_bgfx_package_include_dir}/bgfx")
file(COPY "${_bx_source_dir}/include/bx"
    DESTINATION "${_bgfx_package_include_dir}")
file(COPY "${_bx_source_dir}/include/tinystl"
    DESTINATION "${_bgfx_package_include_dir}/bx")
file(COPY "${_bx_source_dir}/include/compat/${_bgfx_bx_compat_platform}"
    DESTINATION "${_bgfx_package_include_dir}/bx/compat")
file(COPY "${_bimg_source_dir}/include/bimg"
    DESTINATION "${_bgfx_package_include_dir}")

set_property(TARGET bgfx PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${_bgfx_source_dir}/include>;$<INSTALL_INTERFACE:include>")
set_property(TARGET bx PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${_bx_source_dir}/include>;$<BUILD_INTERFACE:${_bx_source_dir}/3rdparty>;$<BUILD_INTERFACE:${_bx_source_dir}/include/compat/${_bgfx_bx_compat_platform}>;$<INSTALL_INTERFACE:include>;$<INSTALL_INTERFACE:include/bx/compat/${_bgfx_bx_compat_platform}>")

# BGFX headers include BX platform headers, and the BGFX archive keeps
# BX/BIMG as private link dependencies. Put BX's required MSVC language flags
# on each exported target so consumers inherit them even across link-only edges.
if(MSVC)
    foreach(_bgfx_target IN ITEMS bgfx bx bimg)
        target_compile_options(${_bgfx_target} PUBLIC
            "$<$<CXX_COMPILER_ID:MSVC>:/Zc:__cplusplus>"
            "$<$<CXX_COMPILER_ID:MSVC>:/Zc:preprocessor>"
        )
    endforeach()
endif()

set_property(TARGET bimg PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${_bimg_source_dir}/include>;$<INSTALL_INTERFACE:include>")
telos_install_dependency_package(bgfx
    VERSION 1.168.9637-616
    TARGETS bgfx bx bimg
    INCLUDE_DIRECTORIES "${_bgfx_package_include_dir}"
    ALIASES BGFX::BGFX=bgfx
    COMPONENT BGFXPackage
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
