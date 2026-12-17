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
