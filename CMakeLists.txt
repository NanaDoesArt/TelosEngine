cmake_minimum_required(VERSION 3.21)

# CMake 4 removed compatibility with policy versions older than 3.5. Some
# pinned third-party projects (notably EA Base, pulled in by EASTL) still
# declare older minimum versions. Apply a modern policy baseline to child
# projects regardless of whether the workspace is configured via presets.
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)

# Enable target-scoped MSVC runtime selection. HeaderTool consumes the official
# LLVM Windows archives, which are built against the static MSVC runtime.
cmake_policy(SET CMP0091 NEW)

project(TelosEngine LANGUAGES CXX)


set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The reflection macros dispatch on their argument count. MSVC's traditional preprocessor
# treats __VA_ARGS__ as one unexpanded token when it is forwarded to another macro, so
# RREFLECT_FUNCTION(Owner, Member) would select the one-argument form. The conformant
# preprocessor expands arguments left to right as C++20 requires.
if(MSVC)
    add_compile_options(/Zc:preprocessor)
endif()

set(CMAKE_OBJECT_PATH_MAX 240)

# Every runtime engine module is a shared library. Some third-party dependencies are static libraries,
# so position-independent code is enabled for module code and any static dependency objects.
# Windows has no such requirement, so the setting costs nothing there.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Allow Linux (.so) and macOS (.dylib) executables to load modules from their own folder
if(APPLE)
    set(CMAKE_BUILD_RPATH "@executable_path")
    set(CMAKE_INSTALL_RPATH "@executable_path")
elseif(UNIX)
    set(CMAKE_BUILD_RPATH "$ORIGIN")
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
endif()

# Auto-generate .gitignore if missing
# NOTE: the per-project and per-module CMakeLists.txt files are generated from Templates/ on every
# configure, so they must not be committed. If you already have a .gitignore, add those two lines by hand.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.gitignore")
    file(WRITE "${CMAKE_CURRENT_SOURCE_DIR}/.gitignore"
            "# Telos Automated Git Ignore\n"
            "Intermediate/\n"
            "Build/\n"
            ".idea/\n"
            ".vs/\n"
            "cmake-build-*/\n"
            "*.user\n"
            "\n"
            "# Generated from Templates/ on every configure\n"
            "/*/CMakeLists.txt\n"
            "/*/Source/*/CMakeLists.txt\n"
            "\n"
            "# Generated module boilerplate: IMPLEMENT_MODULE lives here, one per module.\n"
            "*.gen.cpp\n"
    )
endif()

# Unified output path for Single-Config (Ninja) and Multi-Config (VS/Xcode) generators.
# $<CONFIG> expands to Debug/Release/etc. for every generator, so no per-config overrides are needed.
set(CENTRAL_BIN "${CMAKE_CURRENT_SOURCE_DIR}/Build/Binaries/$<CONFIG>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CENTRAL_BIN}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CENTRAL_BIN}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CENTRAL_BIN}")

# Preserve the Telos test choice independently from BUILD_TESTING, which is
# disabled globally for fetched third-party projects in Engine/Dependencies.cmake.
# Migrate an existing -DBUILD_TESTING=ON request to the persistent Telos option.
if(NOT DEFINED TELOS_BUILD_TESTING)
    if(DEFINED BUILD_TESTING)
        set(TELOS_BUILD_TESTING "${BUILD_TESTING}" CACHE BOOL "Build and register Telos Engine tests")
    else()
        set(TELOS_BUILD_TESTING OFF CACHE BOOL "Build and register Telos Engine tests")
    endif()
endif()

# Keep upstream dependency test suites disabled without erasing the Telos test choice.
set(BUILD_TESTING OFF CACHE BOOL "Disable third-party dependency tests" FORCE)
include(CTest)
if(TELOS_BUILD_TESTING)
    enable_testing()
endif()

include("${CMAKE_SOURCE_DIR}/Templates/EngineMacros.cmake")
include("${CMAKE_SOURCE_DIR}/Templates/ShaderCompilation.cmake")
telos_orchestrate_workspace()

# Build-tool projects own their fixture tests. The workspace discovers
# their test descriptors just like it discovers their build stages, so the
# root project does not need to know individual tool names or commands.
if(TELOS_BUILD_TESTING)
    get_property(BUILD_TOOL_PROJECTS GLOBAL PROPERTY TELOS_BUILD_TOOL_PROJECTS)
    foreach(BUILD_TOOL_PROJECT_NAME IN LISTS BUILD_TOOL_PROJECTS)
        set(BUILD_TOOL_TESTS_FILE
            "${CMAKE_SOURCE_DIR}/${BUILD_TOOL_PROJECT_NAME}/Tests.cmake")
        if(EXISTS "${BUILD_TOOL_TESTS_FILE}")
            include("${BUILD_TOOL_TESTS_FILE}")
        endif()
    endforeach()
endif()
