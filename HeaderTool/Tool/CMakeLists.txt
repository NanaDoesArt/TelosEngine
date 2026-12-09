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
    if(COMMAND llvm_map_components_to_libnames)
        llvm_map_components_to_libnames(TELOS_LLVM_LIBRARIES support)
        target_link_libraries(TelosReflectionHeaderTool PRIVATE ${TELOS_LLVM_LIBRARIES})
    endif()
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
)

if(WIN32)
    add_custom_command(TARGET TelosReflectionHeaderTool POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:TelosReflectionHeaderTool>
            $<TARGET_FILE_DIR:TelosReflectionHeaderTool>
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
endif()

set_property(GLOBAL PROPERTY TELOS_REFLECTION_HEADER_TOOL_TARGET
    TelosReflectionHeaderTool)
