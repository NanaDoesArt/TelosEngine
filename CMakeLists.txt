cmake_minimum_required(VERSION 3.21)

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

# Every engine module is a shared library. Some third-party dependencies are static libraries,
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
            "# Telos Automated Git Ignore\\n"
            "Intermediate/\\n"
            "Build/\\n"
            ".idea/\\n"
            ".vs/\\n"
            "cmake-build-*/\\n"
            "*.user\\n"
            "\\n"
            "# Generated from Templates/ on every configure\\n"
            "/*/CMakeLists.txt\\n"
            "/*/Source/*/CMakeLists.txt\\n"
            "\\n"
            "# Generated module boilerplate: IMPLEMENT_MODULE lives here, one per module.\\n"
            "*.gen.cpp\\n"
    )
endif()

# Unified output path for Single-Config (Ninja) and Multi-Config (VS/Xcode) generators.
# $<CONFIG> expands to Debug/Release/etc. for every generator, so no per-config overrides are needed.
set(CENTRAL_BIN "${CMAKE_CURRENT_SOURCE_DIR}/Build/Binaries/$<CONFIG>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CENTRAL_BIN}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CENTRAL_BIN}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CENTRAL_BIN}")

# Clang is a host-side build dependency for semantic C++ reflection parsing.
# Runtime engine modules do not link against LLVM or Clang.
find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)
add_executable(TelosReflectionHeaderTool
        "${CMAKE_CURRENT_SOURCE_DIR}/HeaderTool/Tool/Main.cpp"
)
target_compile_features(TelosReflectionHeaderTool PRIVATE cxx_std_20)
target_include_directories(TelosReflectionHeaderTool SYSTEM PRIVATE
        ${LLVM_INCLUDE_DIRS}
        ${CLANG_INCLUDE_DIRS}
)
separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_options(TelosReflectionHeaderTool PRIVATE ${LLVM_DEFINITIONS_LIST})

# Keep the production target's link dependencies explicit. Some LLVM/Clang package
# configurations do not propagate LLVM's shared library through clang-cpp.
if(TARGET clang-cpp)
    if(NOT TARGET LLVM)
        message(FATAL_ERROR
            "The LLVM CMake package did not provide the shared LLVM target.")
    endif()

    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        clang-cpp
        LLVM
    )
else()
    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        clangTooling
        clangFrontend
        clangAST
        clangBasic
        clangLex
    )

    llvm_map_components_to_libnames(LLVM_LIBRARIES support)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE ${LLVM_LIBRARIES})
endif()

set_target_properties(TelosReflectionHeaderTool PROPERTIES FOLDER "Tools")
# Ensure the host tool can load shared LLVM/Clang libraries when invoked by a build rule.
set_property(TARGET TelosReflectionHeaderTool APPEND PROPERTY BUILD_RPATH
        ${LLVM_LIBRARY_DIRS} ${CLANG_LIBRARY_DIRS})
if(WIN32)
    add_custom_command(TARGET TelosReflectionHeaderTool POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_RUNTIME_DLLS:TelosReflectionHeaderTool>
                    $<TARGET_FILE_DIR:TelosReflectionHeaderTool>
            COMMAND_EXPAND_LISTS
            VERBATIM
    )
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(
        NAME ReflectionHeaderToolDiscovery
        COMMAND ${CMAKE_COMMAND}
            -DTOOL=$<TARGET_FILE:TelosReflectionHeaderTool>
            -DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/HeaderTool/Tests/Fixtures/ReflectionFixture.h
            -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/HeaderToolTests/ReflectionFixture.gen.cpp
            -P ${CMAKE_CURRENT_SOURCE_DIR}/HeaderTool/Tests/VerifyReflectionHeaderTool.cmake
    )
endif()

include("${CMAKE_SOURCE_DIR}/Templates/EngineMacros.cmake")
telos_orchestrate_workspace()
