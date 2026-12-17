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
