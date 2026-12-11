# Host-side semantic C++ reflection parsing.
# LLVM/Clang are build dependencies of the HeaderTool project only; runtime
# modules and packaged applications do not link against these libraries.

# The upstream Windows installer intentionally omits the development CMake
# packages. When they are not available, bootstrap the pinned LLVM development
# archive into the build tree so local builds and CI use the same toolchain.
set(TELOS_LLVM_VERSION "18.1.8")
set(TELOS_LLVM_ROOT "" CACHE PATH
    "Root of an LLVM/Clang development installation (must contain lib/cmake/llvm and lib/cmake/clang)")
option(TELOS_AUTO_DOWNLOAD_LLVM
    "Download the pinned LLVM/Clang development package when it is not installed" ON)

if(WIN32)
    if(TELOS_LLVM_ROOT)
        set(LLVM_DIR "${TELOS_LLVM_ROOT}/lib/cmake/llvm" CACHE PATH "LLVM package directory" FORCE)
        set(Clang_DIR "${TELOS_LLVM_ROOT}/lib/cmake/clang" CACHE PATH "Clang package directory" FORCE)
    endif()

    find_package(LLVM QUIET CONFIG)
    if(NOT LLVM_FOUND AND TELOS_AUTO_DOWNLOAD_LLVM)
        set(_telos_llvm_archive
            "${CMAKE_BINARY_DIR}/_deps/clang+llvm-${TELOS_LLVM_VERSION}-x86_64-pc-windows-msvc.tar.xz")
        set(_telos_llvm_extract_dir "${CMAKE_BINARY_DIR}/_deps/llvm-${TELOS_LLVM_VERSION}-windows")
        set(_telos_llvm_archive_url
            "https://github.com/llvm/llvm-project/releases/download/llvmorg-${TELOS_LLVM_VERSION}/clang%2Bllvm-${TELOS_LLVM_VERSION}-x86_64-pc-windows-msvc.tar.xz")

        file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/_deps")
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

        if(NOT EXISTS "${_telos_llvm_extract_dir}")
            message(STATUS "[Telos] Extracting LLVM/Clang development package ...")
            file(MAKE_DIRECTORY "${_telos_llvm_extract_dir}")
            file(ARCHIVE_EXTRACT
                INPUT "${_telos_llvm_archive}"
                DESTINATION "${_telos_llvm_extract_dir}")
        endif()

        file(GLOB_RECURSE _telos_llvm_config
            "${_telos_llvm_extract_dir}/LLVMConfig.cmake")
        if(_telos_llvm_config)
            list(GET _telos_llvm_config 0 _telos_llvm_config_file)
            get_filename_component(LLVM_DIR "${_telos_llvm_config_file}" DIRECTORY)
            set(LLVM_DIR "${LLVM_DIR}" CACHE PATH "LLVM package directory" FORCE)
            get_filename_component(_telos_llvm_root "${LLVM_DIR}/../../.." ABSOLUTE)
            set(Clang_DIR "${_telos_llvm_root}/lib/cmake/clang" CACHE PATH "Clang package directory" FORCE)
        endif()
    endif()
endif()

find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)

# The host executable is a project-owned build target, separate from the
# runtime HeaderTool module and packaged HeaderTool application.
add_subdirectory(Tool)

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
