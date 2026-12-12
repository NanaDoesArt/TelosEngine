# Host-side Clang LibTooling executable.
#
# This target belongs to the HeaderTool project, but is not one of its runtime
# modules and is not part of its packaged executable. The workspace reflection
# prebuild depends on it directly.
add_executable(TelosReflectionHeaderTool EXCLUDE_FROM_ALL Main.cpp)
target_compile_features(TelosReflectionHeaderTool PRIVATE cxx_std_20)
target_include_directories(TelosReflectionHeaderTool SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
    ${CLANG_INCLUDE_DIRS}
)
separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_options(TelosReflectionHeaderTool PRIVATE ${LLVM_DEFINITIONS_LIST})

# On Linux, prefer Clang's component libraries over the monolithic
# clang-cpp shared library. The component targets are static in the Ubuntu
# LLVM development packages used by CI.
if(UNIX AND NOT APPLE)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        clangTooling
        clangFrontend
        clangAST
        clangBasic
        clangLex
    )
elseif(TARGET clang-cpp)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE clang-cpp)
else()
    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        clangTooling
        clangFrontend
        clangAST
        clangBasic
        clangLex
    )
endif()

# Do not pull in the 129 MB monolithic libLLVM shared object on Linux.
# Link LLVM Support from its static component archive instead. The Clang
# component archives above then resolve their LLVM references without shipping
# a monolithic shared runtime in the checked-in BuildTools distribution.
if(UNIX AND NOT APPLE)
    find_file(TELOS_LLVM_SUPPORT_STATIC_LIBRARY
        NAMES libLLVMSupport.a
        PATHS ${LLVM_LIBRARY_DIRS}
        NO_DEFAULT_PATH
    )
    if(NOT TELOS_LLVM_SUPPORT_STATIC_LIBRARY)
        message(FATAL_ERROR
            "[Telos] The static LLVMSupport archive was not found in ${LLVM_LIBRARY_DIRS}.")
    endif()
    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        "${TELOS_LLVM_SUPPORT_STATIC_LIBRARY}"
    )
elseif(COMMAND llvm_map_components_to_libnames)
    llvm_map_components_to_libnames(TELOS_LLVM_LIBRARIES support)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE ${TELOS_LLVM_LIBRARIES})
elseif(TARGET LLVM)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE LLVM)
else()
    message(FATAL_ERROR
        "[Telos] LLVM package did not provide a linkable Support component.")
endif()

# Build-tool executables are release outputs, not runtime engine binaries.
# Keep them in the source tree's platform-specific BuildTools directory so
# the workspace can reuse the exact executable on subsequent configurations.
set(TELOS_BUILD_TOOLS_DIR
    "${CMAKE_SOURCE_DIR}/BuildTools/${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
file(MAKE_DIRECTORY "${TELOS_BUILD_TOOLS_DIR}")
set_target_properties(TelosReflectionHeaderTool PROPERTIES
    FOLDER "BuildTools"
    RUNTIME_OUTPUT_DIRECTORY "${TELOS_BUILD_TOOLS_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${TELOS_BUILD_TOOLS_DIR}"
    BUILD_RPATH "${LLVM_LIBRARY_DIRS};${CLANG_LIBRARY_DIRS}"
)
# Multi-config generators append the configuration name unless an explicit
# per-configuration output directory is provided. Keep Release at the canonical
# platform path and isolate non-Release builds beneath their configuration.
foreach(CONFIGURATION DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    if(CONFIGURATION STREQUAL "RELEASE")
        set(CONFIGURATION_OUTPUT_DIR "${TELOS_BUILD_TOOLS_DIR}")
    else()
        set(CONFIGURATION_OUTPUT_DIR "${TELOS_BUILD_TOOLS_DIR}/${CONFIGURATION}")
    endif()
    set_target_properties(TelosReflectionHeaderTool PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_${CONFIGURATION} "${CONFIGURATION_OUTPUT_DIR}"
        LIBRARY_OUTPUT_DIRECTORY_${CONFIGURATION} "${CONFIGURATION_OUTPUT_DIR}"
    )
endforeach()

# Bundle Clang's builtin headers beside the executable so it remains usable
# without depending on the original LLVM installation path.
add_custom_command(TARGET TelosReflectionHeaderTool POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:TelosReflectionHeaderTool>/clang-resource/include"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${TELOS_CLANG_RESOURCE_DIR}/include"
        "$<TARGET_FILE_DIR:TelosReflectionHeaderTool>/clang-resource/include"
    VERBATIM
)

if(WIN32)
    add_custom_command(TARGET TelosReflectionHeaderTool POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DTELOS_RUNTIME_DLLS=$<JOIN:$<TARGET_RUNTIME_DLLS:TelosReflectionHeaderTool>,|>"
            "-DTELOS_RUNTIME_DLL_DEST=$<TARGET_FILE_DIR:TelosReflectionHeaderTool>"
            -P "${CMAKE_CURRENT_LIST_DIR}/CopyRuntimeDlls.cmake"
        VERBATIM
    )
endif()

# The pre-build project template registers this target as the workspace's
# prebuild executable; no reflection-specific wiring belongs here.
