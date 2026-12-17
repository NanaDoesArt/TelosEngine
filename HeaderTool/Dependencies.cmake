include("${CMAKE_SOURCE_DIR}/Templates/Dependencies.cmake")

# Host-side semantic C++ reflection parsing.
# LLVM/Clang are build dependencies of the HeaderTool project only; runtime
# modules and packaged applications do not link against these libraries.

function(telos_setup_llvm_dependency NAME SOURCE_DIR BINARY_DIR)
    # The upstream Windows installer intentionally omits the development CMake
    # packages. When they are not available, bootstrap the pinned LLVM development
    # archive into the build tree so local builds and CI use the same toolchain.
    set(TELOS_LLVM_VERSION "19.1.7")
    set(TELOS_LLVM_ROOT "" CACHE PATH
        "Root of an LLVM/Clang development installation (must contain lib/cmake/llvm and lib/cmake/clang)")
    option(TELOS_AUTO_DOWNLOAD_LLVM
        "Download the pinned LLVM/Clang development package when it is not installed" ON)
    
    if(WIN32)
        if(TELOS_LLVM_ROOT)
            set(LLVM_DIR "${TELOS_LLVM_ROOT}/lib/cmake/llvm" CACHE PATH "LLVM package directory" FORCE)
            set(Clang_DIR "${TELOS_LLVM_ROOT}/lib/cmake/clang" CACHE PATH "Clang package directory" FORCE)
        endif()

        # Keep this large host SDK outside the checkout for developers. CI can
        # override the cache root to place it in its normal actions/cache path.
        if(NOT TELOS_LLVM_CACHE_DIR)
            if(DEFINED ENV{LOCALAPPDATA} AND NOT "$ENV{LOCALAPPDATA}" STREQUAL "")
                set(_telos_llvm_cache_default "$ENV{LOCALAPPDATA}/TelosEngine/LLVM")
            else()
                set(_telos_llvm_cache_default "${CMAKE_BINARY_DIR}/_deps")
            endif()
            set(TELOS_LLVM_CACHE_DIR "${_telos_llvm_cache_default}" CACHE PATH
                "Cache directory for the downloaded LLVM/Clang host SDK" FORCE)
        endif()

        find_package(LLVM QUIET CONFIG)
        if(NOT LLVM_FOUND AND TELOS_AUTO_DOWNLOAD_LLVM)
            set(_telos_llvm_archive
                "${TELOS_LLVM_CACHE_DIR}/clang+llvm-${TELOS_LLVM_VERSION}-x86_64-pc-windows-msvc.tar.xz")
            set(_telos_llvm_extract_dir "${TELOS_LLVM_CACHE_DIR}/llvm-${TELOS_LLVM_VERSION}-windows")
            set(_telos_llvm_archive_url
                "https://github.com/llvm/llvm-project/releases/download/llvmorg-${TELOS_LLVM_VERSION}/clang%2Bllvm-${TELOS_LLVM_VERSION}-x86_64-pc-windows-msvc.tar.xz")

            file(MAKE_DIRECTORY "${TELOS_LLVM_CACHE_DIR}")
            file(GLOB_RECURSE _telos_llvm_config
                "${_telos_llvm_extract_dir}/LLVMConfig.cmake")

            # A directory left by an interrupted extraction is not a valid cache.
            if(NOT _telos_llvm_config)
                if(EXISTS "${_telos_llvm_extract_dir}")
                    file(REMOVE_RECURSE "${_telos_llvm_extract_dir}")
                endif()

                if(NOT EXISTS "${_telos_llvm_archive}")
                    message(STATUS
                        "[Telos] Downloading LLVM/Clang ${TELOS_LLVM_VERSION} development package "
                        "(approximately 1 GB) ...")
                    file(DOWNLOAD "${_telos_llvm_archive_url}" "${_telos_llvm_archive}"
                        SHOW_PROGRESS
                        TLS_VERIFY ON
                        STATUS _telos_llvm_download_status)
                    list(GET _telos_llvm_download_status 0 _telos_llvm_download_code)
                    if(NOT _telos_llvm_download_code EQUAL 0)
                        list(GET _telos_llvm_download_status 1 _telos_llvm_download_message)
                        file(REMOVE "${_telos_llvm_archive}")
                        message(FATAL_ERROR
                            "[Telos] Failed to download LLVM/Clang ${TELOS_LLVM_VERSION}: "
                            "${_telos_llvm_download_message}")
                    endif()
                endif()

                message(STATUS "[Telos] Extracting LLVM/Clang development package ...")
                file(MAKE_DIRECTORY "${_telos_llvm_extract_dir}")
                file(ARCHIVE_EXTRACT
                    INPUT "${_telos_llvm_archive}"
                    DESTINATION "${_telos_llvm_extract_dir}")
                file(GLOB_RECURSE _telos_llvm_config
                    "${_telos_llvm_extract_dir}/LLVMConfig.cmake")
            endif()

            if(_telos_llvm_config)
                list(GET _telos_llvm_config 0 _telos_llvm_config_file)
                get_filename_component(LLVM_DIR "${_telos_llvm_config_file}" DIRECTORY)
                set(LLVM_DIR "${LLVM_DIR}" CACHE PATH "LLVM package directory" FORCE)
                get_filename_component(_telos_llvm_root "${LLVM_DIR}/../../.." ABSOLUTE)
                set(Clang_DIR "${_telos_llvm_root}/lib/cmake/clang" CACHE PATH "Clang package directory" FORCE)
            else()
                message(FATAL_ERROR
                    "[Telos] LLVM/Clang archive was extracted, but LLVMConfig.cmake was not found.")
            endif()
        endif()
    endif()
    
    find_package(LLVM REQUIRED CONFIG)
    find_package(Clang REQUIRED CONFIG)
    
    # LLVM 19.1.7's Windows binary package exports LLVMDebugInfoPDB with an
    # absolute path to the DIA SDK from the LLVM build machine (VS 2019 Professional).
    # That path is invalid on other Visual Studio editions/versions. Redirect the
    # imported target to the DIA SDK belonging to the active Visual Studio install.
    if(WIN32 AND TARGET LLVMDebugInfoPDB)
        get_target_property(_telos_pdb_link_libraries
            LLVMDebugInfoPDB INTERFACE_LINK_LIBRARIES)
        if(_telos_pdb_link_libraries MATCHES "2019/Professional/DIA SDK/lib/amd64/diaguids\\.lib")
            set(_telos_vs_installation "")
    
            if(CMAKE_GENERATOR_INSTANCE AND
               EXISTS "${CMAKE_GENERATOR_INSTANCE}/DIA SDK/lib/amd64/diaguids.lib")
                set(_telos_vs_installation "${CMAKE_GENERATOR_INSTANCE}")
            elseif(DEFINED ENV{VSINSTALLDIR} AND
                   EXISTS "$ENV{VSINSTALLDIR}DIA SDK/lib/amd64/diaguids.lib")
                file(TO_CMAKE_PATH "$ENV{VSINSTALLDIR}" _telos_vs_installation)
            else()
                find_program(_telos_vswhere vswhere
                    HINTS
                        "$ENV{ProgramFiles(x86)}/Microsoft Visual Studio/Installer"
                        "$ENV{ProgramFiles}/Microsoft Visual Studio/Installer")
                if(_telos_vswhere)
                    execute_process(
                        COMMAND "${_telos_vswhere}" -latest -products *
                            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64
                            -property installationPath
                        RESULT_VARIABLE _telos_vswhere_result
                        OUTPUT_VARIABLE _telos_vs_installation
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
                    if(NOT _telos_vswhere_result EQUAL 0)
                        set(_telos_vs_installation "")
                    endif()
                endif()
            endif()
    
            set(_telos_dia_guids "${_telos_vs_installation}/DIA SDK/lib/amd64/diaguids.lib")
            if(NOT EXISTS "${_telos_dia_guids}")
                message(FATAL_ERROR
                    "[Telos] LLVM's Windows package references the VS 2019 DIA SDK, "
                    "but the active Visual Studio DIA SDK could not be located. "
                    "Install the C++ build tools/DIA SDK or set VSINSTALLDIR.")
            endif()
    
            string(REGEX REPLACE
                "[A-Za-z]:/Program Files \\(x86\\)/Microsoft Visual Studio/2019/Professional/DIA SDK/lib/amd64/diaguids\\.lib"
                "${_telos_dia_guids}"
                _telos_pdb_link_libraries
                "${_telos_pdb_link_libraries}")
            set_property(TARGET LLVMDebugInfoPDB PROPERTY
                INTERFACE_LINK_LIBRARIES "${_telos_pdb_link_libraries}")
            message(STATUS "[Telos] Using Visual Studio DIA SDK: ${_telos_dia_guids}")
        endif()
    endif()
    
    # buildASTFromCodeWithArgs does not run the Clang driver to discover its
    # resource directory. Pass the matching Clang installation's resource path
    # explicitly so Clang's intrinsic headers (for example xmmintrin.h) are used
    # ahead of the host compiler's implicit system include directories.
    find_program(TELOS_CLANG_EXECUTABLE
        NAMES clang-${LLVM_VERSION_MAJOR} clang
        HINTS ${LLVM_TOOLS_BINARY_DIR}
    )
    if(NOT TELOS_CLANG_EXECUTABLE)
        message(FATAL_ERROR
            "[Telos] Could not find a Clang executable matching the LLVM package "
            "used by HeaderTool (expected clang-${LLVM_VERSION_MAJOR} or clang).")
    endif()
    execute_process(
        COMMAND "${TELOS_CLANG_EXECUTABLE}" -print-resource-dir
        RESULT_VARIABLE TELOS_CLANG_RESOURCE_DIR_RESULT
        OUTPUT_VARIABLE TELOS_CLANG_RESOURCE_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT TELOS_CLANG_RESOURCE_DIR_RESULT EQUAL 0 OR NOT IS_DIRECTORY "${TELOS_CLANG_RESOURCE_DIR}")
        message(FATAL_ERROR
            "[Telos] Failed to determine the Clang resource directory from "
            "${TELOS_CLANG_EXECUTABLE}.")
    endif()
    set_property(GLOBAL PROPERTY TELOS_CLANG_RESOURCE_DIR "${TELOS_CLANG_RESOURCE_DIR}")

    # The archive is only an extraction intermediate. Keep the verified SDK
    # for reuse, but do not retain another ~1 GB compressed copy beside it.
    if(WIN32 AND DEFINED _telos_llvm_archive AND EXISTS "${_telos_llvm_archive}")
        file(REMOVE "${_telos_llvm_archive}")
    endif()

    foreach(_variable LLVM_INCLUDE_DIRS CLANG_INCLUDE_DIRS LLVM_DEFINITIONS
            CLANG_LIBRARY_DIRS LLVM_LIBRARY_DIRS LLVM_TOOLS_BINARY_DIR
            LLVM_VERSION_MAJOR TELOS_CLANG_RESOURCE_DIR)
        set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_${_variable}" "${${_variable}}")
    endforeach()
endfunction()

# This is a host SDK dependency rather than a fetched CMake subproject. The
# platform-specific SDK discovery/download remains owned by this declaration.
telos_resolve_dependency(LLVM
    VERSION 19.1.7
    TARGETS clangTooling clangFrontend clangAST clangBasic clangLex
    SOURCE_SETUP telos_setup_llvm_dependency
)

foreach(_variable LLVM_INCLUDE_DIRS CLANG_INCLUDE_DIRS LLVM_DEFINITIONS
        CLANG_LIBRARY_DIRS LLVM_LIBRARY_DIRS LLVM_TOOLS_BINARY_DIR
        LLVM_VERSION_MAJOR TELOS_CLANG_RESOURCE_DIR)
    get_property(_value GLOBAL PROPERTY "TELOS_DEPENDENCY_LLVM_${_variable}")
    set(${_variable} "${_value}")
endforeach()
set_property(GLOBAL PROPERTY TELOS_CLANG_RESOURCE_DIR "${TELOS_CLANG_RESOURCE_DIR}")
