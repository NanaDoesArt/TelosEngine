# Reflection header tool build dependencies and target configuration.
#
# This is a host-side Engine tool. It is deliberately not an Engine runtime module:
# LLVM/Clang are used only while generating reflected registration sources.

find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)

set(TOOL_ROLE "REFLECTION_HEADER_TOOL")
set(TOOL_SOURCE_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/Main.cpp"
)

set(TOOL_SYSTEM_INCLUDE_DIRECTORIES
    ${LLVM_INCLUDE_DIRS}
    ${CLANG_INCLUDE_DIRS}
)

separate_arguments(TOOL_COMPILE_OPTIONS NATIVE_COMMAND "${LLVM_DEFINITIONS}")

# Some LLVM/Clang package configurations do not propagate LLVM's shared library
# through clang-cpp, so keep the dependency explicit.
if(TARGET clang-cpp)
    if(NOT TARGET LLVM)
        message(FATAL_ERROR
            "The LLVM CMake package did not provide the shared LLVM target.")
    endif()

    set(TOOL_LINK_LIBRARIES clang-cpp LLVM)
else()
    set(TOOL_LINK_LIBRARIES
        clangTooling
        clangFrontend
        clangAST
        clangBasic
        clangLex
    )

    llvm_map_components_to_libnames(LLVM_LIBRARIES support)
    list(APPEND TOOL_LINK_LIBRARIES ${LLVM_LIBRARIES})
endif()

set(TOOL_BUILD_RPATH
    ${LLVM_LIBRARY_DIRS}
    ${CLANG_LIBRARY_DIRS}
)
