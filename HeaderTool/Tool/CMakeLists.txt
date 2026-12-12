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

if(TARGET clang-cpp)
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

# Clang's shared LibTooling library does not consistently expose LLVM's
# shared library as a transitive link dependency (notably on Debian/Ubuntu).
# Resolve LLVM's Support component through the package helper so the correct
# shared or component library is selected for the active LLVM installation.
if(COMMAND llvm_map_components_to_libnames)
    llvm_map_components_to_libnames(TELOS_LLVM_LIBRARIES support)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE ${TELOS_LLVM_LIBRARIES})
elseif(TARGET LLVM)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE LLVM)
else()
    message(FATAL_ERROR
        "[Telos] LLVM package did not provide a linkable Support component.")
endif()

set_target_properties(TelosReflectionHeaderTool PROPERTIES
    FOLDER "Tools"
    BUILD_RPATH "${LLVM_LIBRARY_DIRS};${CLANG_LIBRARY_DIRS}"
    INSTALL_RPATH "$ORIGIN/lib"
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

# Stage a distributable prebuilt layout: executable, runtime libraries, and
# Clang builtin headers. The workspace discovers these beside the executable.
install(TARGETS TelosReflectionHeaderTool
    RUNTIME_DEPENDENCY_SET TelosReflectionHeaderToolRuntime
    RUNTIME DESTINATION "."
)
if(WIN32)
    install(RUNTIME_DEPENDENCY_SET TelosReflectionHeaderToolRuntime
        DESTINATION "."
        PRE_EXCLUDE_REGEXES "api-ms-win-.*" "ext-ms-win-.*"
        POST_EXCLUDE_REGEXES ".*[Ww]indows[/\\\\]System32[/\\\\].*"
    )
else()
    install(RUNTIME_DEPENDENCY_SET TelosReflectionHeaderToolRuntime
        DESTINATION "lib"
        PRE_EXCLUDE_REGEXES "api-ms-win-.*" "ext-ms-win-.*"
        POST_EXCLUDE_REGEXES ".*[/\\\\]libc\\\\.so.*" ".*[/\\\\]libm\\\\.so.*" ".*[/\\\\]libpthread\\\\.so.*" ".*[/\\\\]libdl\\\\.so.*" ".*[/\\\\]ld-linux.*"
    )
endif()

get_property(TELOS_TOOL_CLANG_RESOURCE_DIR GLOBAL PROPERTY TELOS_CLANG_RESOURCE_DIR)
if(TELOS_TOOL_CLANG_RESOURCE_DIR AND IS_DIRECTORY "${TELOS_TOOL_CLANG_RESOURCE_DIR}/include")
    install(DIRECTORY "${TELOS_TOOL_CLANG_RESOURCE_DIR}/include/"
        DESTINATION "clang-resource/include"
    )
endif()
# The pre-build project template registers this target as the workspace's
# prebuild executable; no reflection-specific wiring belongs here.
