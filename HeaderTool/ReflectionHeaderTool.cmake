# Adds the Clang-based reflection header tool.

function(telos_add_reflection_header_tool TargetName SourceFile)
    find_package(LLVM REQUIRED CONFIG)
    find_package(Clang REQUIRED CONFIG)

    add_executable(${TargetName} "${SourceFile}")
    target_compile_features(${TargetName} PRIVATE cxx_std_20)
    target_include_directories(${TargetName} SYSTEM PRIVATE
        ${LLVM_INCLUDE_DIRS}
        ${CLANG_INCLUDE_DIRS}
    )

    separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND "${LLVM_DEFINITIONS}")
    target_compile_options(${TargetName} PRIVATE ${LLVM_DEFINITIONS_LIST})

    # Some LLVM/Clang package configurations do not propagate LLVM's shared
    # library through clang-cpp, so keep the dependency explicit.
    if(TARGET clang-cpp)
        if(NOT TARGET LLVM)
            message(FATAL_ERROR
                "The LLVM CMake package did not provide the shared LLVM target.")
        endif()

        target_link_libraries(${TargetName} PRIVATE
            clang-cpp
            LLVM
        )
    else()
        target_link_libraries(${TargetName} PRIVATE
            clangTooling
            clangFrontend
            clangAST
            clangBasic
            clangLex
        )

        llvm_map_components_to_libnames(LLVM_LIBRARIES support)
        target_link_libraries(${TargetName} PRIVATE ${LLVM_LIBRARIES})
    endif()

    set_target_properties(${TargetName} PROPERTIES FOLDER "Tools")
    set_property(TARGET ${TargetName} APPEND PROPERTY BUILD_RPATH
        ${LLVM_LIBRARY_DIRS}
        ${CLANG_LIBRARY_DIRS}
    )

    if(WIN32)
        add_custom_command(TARGET ${TargetName} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:${TargetName}>
                $<TARGET_FILE_DIR:${TargetName}>
            COMMAND_EXPAND_LISTS
            VERBATIM
        )
    endif()
endfunction()
