include_guard(GLOBAL)

# Slang is the engine's shader authoring language. The compiler is a checked-in
# host build tool, just like HeaderTool; project authors do not install it.
function(telos_find_slang_compiler OUT_VARIABLE)
    set(_telos_slang_platform
        "${CMAKE_HOST_SYSTEM_NAME}-${CMAKE_HOST_SYSTEM_PROCESSOR}")
    if(WIN32)
        set(_telos_slang_executable "slangc.exe")
    else()
        set(_telos_slang_executable "slangc")
    endif()

    set(_telos_slang_path
        "${CMAKE_SOURCE_DIR}/BuildTools/${_telos_slang_platform}/${_telos_slang_executable}")
    if(NOT EXISTS "${_telos_slang_path}")
        message(FATAL_ERROR
            "[Telos] The Slang shader compiler is missing: ${_telos_slang_path}. "
            "Restore the checked-in Slang distribution for this host platform.")
    endif()

    set(${OUT_VARIABLE} "${_telos_slang_path}" PARENT_SCOPE)
endfunction()

# Compile one Slang entry point to a backend-neutral SPIR-V intermediate.
# Backend packaging is deliberately a later step: SPIR-V is not a BGFX shader
# binary and must never be passed directly to bgfx::createShader().
#
# Required arguments:
#   SOURCE       Slang source file
#   ENTRY_POINT  Slang entry-point function
#   STAGE        vertex, fragment, or compute
#   OUTPUT       Generated SPIR-V output path
#
# Optional arguments:
#   INCLUDE_DIRS Additional Slang include search directories
#   DEFINES      Preprocessor definitions (NAME or NAME=VALUE)
function(telos_compile_slang_shader)
    cmake_parse_arguments(SHADER "" "SOURCE;ENTRY_POINT;STAGE;OUTPUT"
        "INCLUDE_DIRS;DEFINES" ${ARGN})

    foreach(_required SOURCE ENTRY_POINT STAGE OUTPUT)
        if(NOT SHADER_${_required})
            message(FATAL_ERROR
                "telos_compile_slang_shader requires ${_required}.")
        endif()
    endforeach()

    if(NOT SHADER_STAGE MATCHES "^(vertex|fragment|compute)$")
        message(FATAL_ERROR
            "Unsupported Slang shader stage '${SHADER_STAGE}'. "
            "Expected vertex, fragment, or compute.")
    endif()

    if(NOT IS_ABSOLUTE "${SHADER_SOURCE}")
        get_filename_component(SHADER_SOURCE
            "${SHADER_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    if(NOT EXISTS "${SHADER_SOURCE}")
        message(FATAL_ERROR "Slang shader source does not exist: ${SHADER_SOURCE}")
    endif()

    telos_find_slang_compiler(_telos_slang_compiler)

    set(_telos_slang_arguments
        -target spirv
        -entry ${SHADER_ENTRY_POINT}
        -stage ${SHADER_STAGE}
        -o "${SHADER_OUTPUT}"
    )
    foreach(_include_dir IN LISTS SHADER_INCLUDE_DIRS)
        list(APPEND _telos_slang_arguments -I "${_include_dir}")
    endforeach()
    foreach(_definition IN LISTS SHADER_DEFINES)
        list(APPEND _telos_slang_arguments -D "${_definition}")
    endforeach()

    get_filename_component(_output_directory "${SHADER_OUTPUT}" DIRECTORY)
    add_custom_command(
        OUTPUT "${SHADER_OUTPUT}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_output_directory}"
        COMMAND "${_telos_slang_compiler}"
            "${SHADER_SOURCE}" ${_telos_slang_arguments}
        DEPENDS "${SHADER_SOURCE}" "${_telos_slang_compiler}"
        COMMENT "Compiling Slang shader ${SHADER_ENTRY_POINT} (${SHADER_STAGE})..."
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
endfunction()
