# Host-side semantic C++ reflection parsing.
# LLVM/Clang are build dependencies of the HeaderTool project only; runtime
# modules and packaged applications do not link against these libraries.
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
