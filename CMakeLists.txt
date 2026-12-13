cmake_minimum_required(VERSION 3.21)

# CMake 4 removed compatibility with policy versions older than 3.5. Some
# pinned third-party projects (notably EA Base, pulled in by EASTL) still
# declare older minimum versions. Apply a modern policy baseline to child
# projects regardless of whether the workspace is configured via presets.
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)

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

include(CTest)
set(TELOS_BUILD_TESTING "${BUILD_TESTING}")

include("${CMAKE_SOURCE_DIR}/Templates/EngineMacros.cmake")
telos_orchestrate_workspace()

# The tests exercise the checked-in prebuilt build tool by default, or the
# source-built tool when engine-developer access is enabled.
if(TELOS_BUILD_TESTING)
    telos_get_build_tool(HeaderTool REFLECTION_TOOL_COMMAND REFLECTION_TOOL_DEPENDENCIES REFLECTION_BUILD_STAGE)

    add_test(
        NAME ReflectionHeaderToolDiscovery
        COMMAND ${CMAKE_COMMAND}
            -DTOOL=${REFLECTION_TOOL_COMMAND}
            -DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Resources/HeaderTool/Fixtures/ReflectionFixture.h
            -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/HeaderToolTests/ReflectionFixture.gen.cpp
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Resources/HeaderTool/VerifyReflectionHeaderTool.cmake
    )

    add_test(
        NAME ReflectionHeaderToolCrossModuleInterfaces
        COMMAND ${CMAKE_COMMAND}
            -DTOOL=${REFLECTION_TOOL_COMMAND}
            -DFIXTURE_DIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Resources/HeaderTool/Fixtures/CrossModule
            -DOUTPUT_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/HeaderToolTests/CrossModule
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Resources/HeaderTool/VerifyReflectionCrossModule.cmake
    )
endif()
