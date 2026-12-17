# This source folder contributes a build-tool executable, not a runtime engine module.
set(MODULE_KIND "BUILD_TOOL")

# The project template discovers this Build.cmake like every other module;
# the workspace invokes this executable during build-time reflection generation.
add_executable(${PARENT_PROJECT_NAME} EXCLUDE_FROM_ALL "${PRIVATE_DIR}/Main.cpp")
foreach(_variable LLVM_INCLUDE_DIRS CLANG_INCLUDE_DIRS LLVM_DEFINITIONS
        CLANG_LIBRARY_DIRS LLVM_LIBRARY_DIRS LLVM_TOOLS_BINARY_DIR LLVM_VERSION_MAJOR)
    get_property(_value GLOBAL PROPERTY "TELOS_DEPENDENCY_LLVM_${_variable}")
    set(${_variable} "${_value}")
endforeach()
get_property(TELOS_CLANG_RESOURCE_DIR GLOBAL PROPERTY TELOS_CLANG_RESOURCE_DIR)
target_compile_features(${PARENT_PROJECT_NAME} PRIVATE cxx_std_20)
if(MSVC)
    # The pinned LLVM/Clang Windows archive is built with /MT. Keep this
    # developer-only executable on the same CRT without changing runtime
    # modules or other projects in the workspace.
    set_property(TARGET ${PARENT_PROJECT_NAME} PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Main.cpp pulls in the Clang/LibTooling headers and exceeds MSVC's default
    # object-section limit (C1128) without a larger object format.
    target_compile_options(${PARENT_PROJECT_NAME} PRIVATE /bigobj)
endif()
target_include_directories(${PARENT_PROJECT_NAME} SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
    ${CLANG_INCLUDE_DIRS}
)
separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_options(${PARENT_PROJECT_NAME} PRIVATE ${LLVM_DEFINITIONS_LIST})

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
    target_link_directories(${PARENT_PROJECT_NAME} PRIVATE ${LLVM_LIBRARY_DIRS})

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

    target_link_options(${PARENT_PROJECT_NAME} PRIVATE "LINKER:--as-needed")
    target_link_libraries(${PARENT_PROJECT_NAME} PRIVATE
        "-Wl,--start-group"
        ${TELOS_CLANG_STATIC_LIBRARIES}
        ${TELOS_LLVM_STATIC_LIBRARIES}
        "-Wl,--end-group"
        ${TELOS_LLVM_SYSTEM_LIBRARIES}
    )
elseif(TARGET clang-cpp)
    target_link_libraries(${PARENT_PROJECT_NAME} PRIVATE clang-cpp)
elseif(TARGET LLVMSupport)
    # Prefer LLVM's imported component target. The component-name helper emits
    # a bare library name (LLVMsupport.lib) that is not guaranteed to match the
    # import library naming in the official Windows development archive.
    target_link_libraries(${PARENT_PROJECT_NAME} PRIVATE
        clangTooling clangFrontend clangAST clangBasic clangLex
        LLVMSupport
    )
elseif(COMMAND llvm_map_components_to_libnames)
    llvm_map_components_to_libnames(TELOS_LLVM_LIBRARIES support)
    target_link_libraries(${PARENT_PROJECT_NAME} PRIVATE
        clangTooling clangFrontend clangAST clangBasic clangLex
        ${TELOS_LLVM_LIBRARIES}
    )
else()
    message(FATAL_ERROR
        "[Telos] LLVM/Clang package did not provide linkable components.")
endif()

# The project template owns the generic BuildTools/<platform> output contract.
set_target_properties(${PARENT_PROJECT_NAME} PROPERTIES
    BUILD_RPATH "${LLVM_LIBRARY_DIRS};${CLANG_LIBRARY_DIRS}"
)

# Bundle Clang's builtin headers beside the executable so it remains usable
# without depending on the original LLVM installation path.
add_custom_command(TARGET ${PARENT_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:${PARENT_PROJECT_NAME}>/clang-resource/include"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${TELOS_CLANG_RESOURCE_DIR}/include"
        "$<TARGET_FILE_DIR:${PARENT_PROJECT_NAME}>/clang-resource/include"
    VERBATIM
)

if(WIN32)
    add_custom_command(TARGET ${PARENT_PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DTELOS_RUNTIME_DLLS=$<JOIN:$<TARGET_RUNTIME_DLLS:${PARENT_PROJECT_NAME}>,|>"
            "-DTELOS_RUNTIME_DLL_DEST=$<TARGET_FILE_DIR:${PARENT_PROJECT_NAME}>"
            -P "${PRIVATE_DIR}/CopyRuntimeDlls.cmake"
        VERBATIM
    )
endif()

# ProjectTemplate.cmake registers this executable with the workspace's
# assigned build stage; no reflection-specific wiring belongs here.
