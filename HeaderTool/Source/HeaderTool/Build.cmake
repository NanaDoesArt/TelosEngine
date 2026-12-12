# Host-side Clang LibTooling executable owned by the HeaderTool module.
set(MODULE_REFLECTION_ENABLED OFF)
# Host-side Clang LibTooling executable owned by the HeaderTool module.
# The project template discovers this Build.cmake like every other module;
# the workspace pre-build stage consumes this executable before runtime builds.
add_executable(TelosReflectionHeaderTool EXCLUDE_FROM_ALL "${PRIVATE_DIR}/Main.cpp")
target_compile_features(TelosReflectionHeaderTool PRIVATE cxx_std_20)
target_include_directories(TelosReflectionHeaderTool SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
    ${CLANG_INCLUDE_DIRS}
)
separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_options(TelosReflectionHeaderTool PRIVATE ${LLVM_DEFINITIONS_LIST})

# On Linux, link Clang and LLVM component archives as one archive group.
# The distro's imported Clang targets pull in the 129 MB monolithic
# libLLVM.so.19.1; direct archive linking keeps the checked-in tool self-contained
# without exceeding GitHub's per-file size limit.
if(UNIX AND NOT APPLE)
    set(TELOS_CLANG_STATIC_COMPONENTS
        clangTooling
        clangFrontend
        clangAST
        clangBasic
        clangLex
        clangParse
        clangDriver
        clangFormat
        clangToolingInclusions
        clangSerialization
        clangSema
        clangAPINotes
        clangEdit
        clangAnalysis
        clangASTMatchers
        clangSupport
        clangToolingCore
        clangRewrite
    )
    set(TELOS_CLANG_STATIC_LIBRARIES "")
    foreach(_component IN LISTS TELOS_CLANG_STATIC_COMPONENTS)
        unset(_component_archive)
        find_file(_component_archive
            NAMES "lib${_component}.a"
            PATHS ${CLANG_LIBRARY_DIRS} ${LLVM_LIBRARY_DIRS}
            NO_DEFAULT_PATH
        )
        if(NOT _component_archive)
            message(FATAL_ERROR
                "[Telos] Static Clang component archive not found: lib${_component}.a")
        endif()
        list(APPEND TELOS_CLANG_STATIC_LIBRARIES "${_component_archive}")
        unset(_component_archive CACHE)
    endforeach()

    find_program(TELOS_LLVM_CONFIG
        NAMES llvm-config-19 llvm-config
        HINTS "${LLVM_TOOLS_BINARY_DIR}"
        REQUIRED
    )
    execute_process(
        COMMAND "${TELOS_LLVM_CONFIG}" --link-static --libs all
        RESULT_VARIABLE _llvm_config_result
        OUTPUT_VARIABLE _llvm_static_libraries
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _llvm_config_result EQUAL 0)
        message(FATAL_ERROR "[Telos] llvm-config failed to report static LLVM components.")
    endif()
    separate_arguments(TELOS_LLVM_STATIC_LIBRARIES NATIVE_COMMAND
        "${_llvm_static_libraries}")
    # Polly is an optional LLVM component and is not installed by the
    # distro's llvm-19-dev package used for the standalone HeaderTool.
    list(FILTER TELOS_LLVM_STATIC_LIBRARIES EXCLUDE REGEX "^-lPolly")
    target_link_directories(TelosReflectionHeaderTool PRIVATE ${LLVM_LIBRARY_DIRS})

    execute_process(
        COMMAND "${TELOS_LLVM_CONFIG}" --link-static --system-libs
        RESULT_VARIABLE _llvm_config_result
        OUTPUT_VARIABLE _llvm_system_libraries
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _llvm_config_result EQUAL 0)
        message(FATAL_ERROR "[Telos] llvm-config failed to report static system libraries.")
    endif()
    separate_arguments(TELOS_LLVM_SYSTEM_LIBRARIES NATIVE_COMMAND
        "${_llvm_system_libraries}")

    target_link_options(TelosReflectionHeaderTool PRIVATE "LINKER:--as-needed")
    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        "-Wl,--start-group"
        ${TELOS_CLANG_STATIC_LIBRARIES}
        ${TELOS_LLVM_STATIC_LIBRARIES}
        "-Wl,--end-group"
        ${TELOS_LLVM_SYSTEM_LIBRARIES}
    )
elseif(TARGET clang-cpp)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE clang-cpp)
elseif(COMMAND llvm_map_components_to_libnames)
    llvm_map_components_to_libnames(TELOS_LLVM_LIBRARIES support)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        clangTooling clangFrontend clangAST clangBasic clangLex
        ${TELOS_LLVM_LIBRARIES}
    )
else()
    message(FATAL_ERROR
        "[Telos] LLVM/Clang package did not provide linkable components.")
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
            -P "${PRIVATE_DIR}/CopyRuntimeDlls.cmake"
        VERBATIM
    )
endif()

# The pre-build project template registers this target as the workspace's
# prebuild executable; no reflection-specific wiring belongs here.
