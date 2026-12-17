cmake_minimum_required(VERSION 3.21)

project(TelosHeaderOnlyDependencyPackageConsumer LANGUAGES CXX)

if(NOT DEFINED TELOS_REPO_ROOT)
    get_filename_component(TELOS_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
endif()

foreach(_required RTM_PACKAGE_PREFIX THREAD_POOL_PACKAGE_PREFIX SDL_PACKAGE_PREFIX FREETYPE_PACKAGE_PREFIX RMLUI_PACKAGE_PREFIX BGFX_PACKAGE_PREFIX TELOS_REPO_ROOT)
    if(NOT DEFINED ${_required} OR NOT IS_DIRECTORY "${${_required}}")
        message(FATAL_ERROR "${_required} must point to an existing directory.")
    endif()
    if(NOT EXISTS "${${_required}}/TelosDependency.cmake" AND
       NOT _required STREQUAL "TELOS_REPO_ROOT")
        message(FATAL_ERROR "${_required} does not contain TelosDependency.cmake.")
    endif()
endforeach()

function(telos_archive_dependency_package NAME VERSION PREFIX TARGETS OUTPUT_ARCHIVE OUTPUT_HASH OUTPUT_URL)
    set(_archive "${CMAKE_CURRENT_BINARY_DIR}/${NAME}-package.zip")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DNAME=${NAME}"
            "-DVERSION=${VERSION}"
            "-DPLATFORM=${CMAKE_SYSTEM_NAME}"
            "-DARCHITECTURE=${CMAKE_SYSTEM_PROCESSOR}"
            "-DCONFIGURATION=Any"
            "-DCOMPILER_ABI=${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
            "-DTARGETS=${TARGETS}"
            "-DPACKAGE_ROOT=${PREFIX}"
            "-DOUTPUT=${_archive}"
            -P "${TELOS_REPO_ROOT}/Templates/PackageDependency.cmake"
        RESULT_VARIABLE _archive_result
        OUTPUT_VARIABLE _archive_output
        ERROR_VARIABLE _archive_error
    )
    if(NOT _archive_result EQUAL 0)
        message(FATAL_ERROR
            "Could not archive ${NAME} package:\n${_archive_output}\n${_archive_error}")
    endif()

    file(SHA256 "${_archive}" _archive_hash)
    file(TO_CMAKE_PATH "${_archive}" _archive_url_path)
    if(WIN32)
        string(PREPEND _archive_url_path "/")
    endif()

    set(${OUTPUT_ARCHIVE} "${_archive}" PARENT_SCOPE)
    set(${OUTPUT_HASH} "${_archive_hash}" PARENT_SCOPE)
    set(${OUTPUT_URL} "file://${_archive_url_path}" PARENT_SCOPE)
endfunction()

telos_archive_dependency_package(
    rtm 2.4.0 "${RTM_PACKAGE_PREFIX}" "RTM;RTM::RTM"
    _rtm_archive _rtm_hash _rtm_url)
telos_archive_dependency_package(
    thread_pool 4.1.0 "${THREAD_POOL_PACKAGE_PREFIX}" "BS_thread_pool"
    _thread_pool_archive _thread_pool_hash _thread_pool_url)
telos_archive_dependency_package(
    SDL3 3.4.20 "${SDL_PACKAGE_PREFIX}" "SDL3::SDL3-static;SDL3::Headers;SDL3::SDL3"
    _sdl_archive _sdl_hash _sdl_url)
telos_archive_dependency_package(
    freetype 2.14.3 "${FREETYPE_PACKAGE_PREFIX}" "freetype;Freetype::Freetype"
    _freetype_archive _freetype_hash _freetype_url)
telos_archive_dependency_package(
    RmlUi 6.3 "${RMLUI_PACKAGE_PREFIX}" "RmlUi::Core"
    _rmlui_archive _rmlui_hash _rmlui_url)
telos_archive_dependency_package(
    bgfx 1.168.9637-616 "${BGFX_PACKAGE_PREFIX}" "bgfx;bx;bimg;BGFX::BGFX"
    _bgfx_archive _bgfx_hash _bgfx_url)

foreach(_prefix RTM_PACKAGE_PREFIX THREAD_POOL_PACKAGE_PREFIX SDL_PACKAGE_PREFIX FREETYPE_PACKAGE_PREFIX RMLUI_PACKAGE_PREFIX BGFX_PACKAGE_PREFIX)
    if(NOT EXISTS "${${_prefix}}/TelosDependency.json")
        message(FATAL_ERROR "The package archiver did not write a manifest for ${_prefix}.")
    endif()
endforeach()

# Exercise the exact PACKAGE-provider path used by ordinary engine builds.
set(TELOS_DEPENDENCY_PROVIDER PACKAGE CACHE STRING "" FORCE)
set(TELOS_DEPENDENCY_CACHE_DIR "${CMAKE_CURRENT_BINARY_DIR}/package-cache" CACHE PATH "" FORCE)
include("${TELOS_REPO_ROOT}/Templates/DependencyPackages.cmake")

telos_resolve_dependency(rtm
    VERSION 2.4.0
    PACKAGE_URL "${_rtm_url}"
    PACKAGE_SHA256 "${_rtm_hash}"
    TARGETS RTM::RTM
)
telos_resolve_dependency(thread_pool
    VERSION 4.1.0
    PACKAGE_URL "${_thread_pool_url}"
    PACKAGE_SHA256 "${_thread_pool_hash}"
    TARGETS BS_thread_pool
)
telos_resolve_dependency(SDL3
    VERSION 3.4.20
    PACKAGE_URL "${_sdl_url}"
    PACKAGE_SHA256 "${_sdl_hash}"
    TARGETS SDL3::SDL3
)
telos_resolve_dependency(freetype
    VERSION 2.14.3
    PACKAGE_URL "${_freetype_url}"
    PACKAGE_SHA256 "${_freetype_hash}"
    TARGETS Freetype::Freetype
)
telos_resolve_dependency(RmlUi
    VERSION 6.3
    PACKAGE_URL "${_rmlui_url}"
    PACKAGE_SHA256 "${_rmlui_hash}"
    TARGETS RmlUi::Core
)
telos_resolve_dependency(bgfx
    VERSION 1.168.9637-616
    PACKAGE_URL "${_bgfx_url}"
    PACKAGE_SHA256 "${_bgfx_hash}"
    TARGETS bgfx
)

foreach(_target RTM RTM::RTM BS_thread_pool Threads::Threads SDL3::SDL3 SDL3::Headers freetype Freetype::Freetype RmlUi::Core bgfx bx bimg BGFX::BGFX)
    if(NOT TARGET "${_target}")
        message(FATAL_ERROR "PACKAGE provider did not define required target '${_target}'.")
    endif()
endforeach()

add_executable(header_only_package_consumer main.cpp)
target_link_libraries(header_only_package_consumer PRIVATE
    RTM::RTM
    BS_thread_pool
    SDL3::SDL3
    Freetype::Freetype
    RmlUi::Core
    bgfx
)
