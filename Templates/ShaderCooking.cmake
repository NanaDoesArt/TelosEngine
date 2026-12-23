include_guard(GLOBAL)
include(CMakeParseArguments)

# Called from <Project>/Shaders/ShaderManifest.cmake. Each entry describes one
# stage/entry point; the same Engine::Shaders compiler handles every backend.
function(telos_add_shader)
    cmake_parse_arguments(SHADER
        ""
        "NAME;SOURCE;STAGE;ENTRY_POINT"
        "BACKENDS;INCLUDE_DIRECTORIES;DEFINITIONS"
        ${ARGN})

    foreach(REQUIRED_FIELD NAME SOURCE STAGE ENTRY_POINT)
        if(NOT SHADER_${REQUIRED_FIELD})
            message(FATAL_ERROR
                "[Telos Shaders] telos_add_shader requires ${REQUIRED_FIELD}.")
        endif()
    endforeach()
    if(NOT SHADER_BACKENDS)
        message(FATAL_ERROR
            "[Telos Shaders] Shader '${SHADER_NAME}' must declare at least one BACKENDS entry.")
    endif()
    if(SHADER_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "[Telos Shaders] Shader '${SHADER_NAME}' has unknown arguments: ${SHADER_UNPARSED_ARGUMENTS}")
    endif()

    if(NOT SHADER_NAME MATCHES "^[A-Za-z0-9_./-]+$"
        OR SHADER_NAME MATCHES "(^|/)\\.\\.(/|$)")
        message(FATAL_ERROR
            "[Telos Shaders] Shader NAME '${SHADER_NAME}' must be a safe relative asset path.")
    endif()

    string(TOUPPER "${SHADER_STAGE}" SHADER_STAGE_UPPER)
    if(NOT SHADER_STAGE_UPPER MATCHES "^(VERTEX|FRAGMENT|COMPUTE)$")
        message(FATAL_ERROR
            "[Telos Shaders] Shader '${SHADER_NAME}' has unsupported STAGE '${SHADER_STAGE}'.")
    endif()

    get_property(PROJECT_NAME GLOBAL PROPERTY TELOS_ACTIVE_SHADER_PROJECT)
    get_property(PROJECT_SHADER_ROOT GLOBAL PROPERTY TELOS_ACTIVE_SHADER_SOURCE_DIR)
    get_property(PROJECT_OUTPUT_DIR GLOBAL PROPERTY TELOS_ACTIVE_SHADER_OUTPUT_DIR)
    get_property(TOOL_COMMAND GLOBAL PROPERTY TELOS_ACTIVE_SHADER_TOOL_COMMAND)
    get_property(TOOL_DEPENDENCIES GLOBAL PROPERTY TELOS_ACTIVE_SHADER_TOOL_DEPENDENCIES)
    get_property(MANIFEST GLOBAL PROPERTY TELOS_ACTIVE_SHADER_MANIFEST)

    get_filename_component(SOURCE_PATH "${SHADER_SOURCE}" ABSOLUTE
        BASE_DIR "${PROJECT_SHADER_ROOT}")
    if(NOT EXISTS "${SOURCE_PATH}")
        message(FATAL_ERROR
            "[Telos Shaders] Shader source '${SHADER_SOURCE}' for '${SHADER_NAME}' does not exist.")
    endif()
    get_filename_component(SOURCE_EXTENSION "${SOURCE_PATH}" EXT)
    if(NOT SOURCE_EXTENSION STREQUAL ".slang")
        message(FATAL_ERROR
            "[Telos Shaders] Shader source '${SOURCE_PATH}' must use the .slang extension.")
    endif()

    set(SHADER_OUTPUTS "")
    foreach(BACKEND IN LISTS SHADER_BACKENDS)
        string(TOUPPER "${BACKEND}" BACKEND_UPPER)
        if(BACKEND_UPPER STREQUAL "VULKAN")
            set(BACKEND_ARGUMENT Vulkan)
            set(BACKEND_EXTENSION spv)
        elseif(BACKEND_UPPER STREQUAL "DIRECT3D11" OR BACKEND_UPPER STREQUAL "D3D11")
            set(BACKEND_ARGUMENT Direct3D11)
            set(BACKEND_EXTENSION dxbc)
        elseif(BACKEND_UPPER STREQUAL "DIRECT3D12" OR BACKEND_UPPER STREQUAL "D3D12")
            set(BACKEND_ARGUMENT Direct3D12)
            set(BACKEND_EXTENSION dxil)
        elseif(BACKEND_UPPER STREQUAL "METAL")
            set(BACKEND_ARGUMENT Metal)
            set(BACKEND_EXTENSION msl)
        elseif(BACKEND_UPPER STREQUAL "OPENGL")
            set(BACKEND_ARGUMENT OpenGL)
            set(BACKEND_EXTENSION spv)
        elseif(BACKEND_UPPER STREQUAL "OPENGLES")
            message(FATAL_ERROR
                "[Telos Shaders] OpenGLES is not cookable yet: Engine::Shaders does not currently provide an ESSL translation path.")
        else()
            message(FATAL_ERROR
                "[Telos Shaders] Shader '${SHADER_NAME}' declares unsupported backend '${BACKEND}'.")
        endif()

        set(OUTPUT_PATH
            "${PROJECT_OUTPUT_DIR}/Assets/Shaders/${SHADER_NAME}/${BACKEND_ARGUMENT}.${BACKEND_EXTENSION}")
        set(DEPFILE_PATH "${OUTPUT_PATH}.d")
        list(APPEND SHADER_OUTPUTS "${OUTPUT_PATH}")

        set(COMMAND_ARGUMENTS
            --source "${SOURCE_PATH}"
            --stage "${SHADER_STAGE_UPPER}"
            --entry "${SHADER_ENTRY_POINT}"
            --backend "${BACKEND_ARGUMENT}"
            --output "${OUTPUT_PATH}"
            --depfile "${DEPFILE_PATH}"
            --working-directory "${CMAKE_SOURCE_DIR}/${PROJECT_NAME}")
        foreach(INCLUDE_DIRECTORY IN LISTS SHADER_INCLUDE_DIRECTORIES)
            get_filename_component(INCLUDE_PATH "${INCLUDE_DIRECTORY}" ABSOLUTE
                BASE_DIR "${PROJECT_SHADER_ROOT}")
            list(APPEND COMMAND_ARGUMENTS --include "${INCLUDE_PATH}")
        endforeach()
        foreach(DEFINITION IN LISTS SHADER_DEFINITIONS)
            list(APPEND COMMAND_ARGUMENTS --define "${DEFINITION}")
        endforeach()

        add_custom_command(
            OUTPUT "${OUTPUT_PATH}"
            BYPRODUCTS "${OUTPUT_PATH}.reflection.json" "${OUTPUT_PATH}.meta.json"
            COMMAND "${TOOL_COMMAND}" ${COMMAND_ARGUMENTS}
            DEPENDS ${TOOL_DEPENDENCIES} "${SOURCE_PATH}" "${MANIFEST}"
            DEPFILE "${DEPFILE_PATH}"
            COMMENT "Cooking ${SHADER_NAME} (${BACKEND_ARGUMENT}, ${SHADER_STAGE_UPPER}) for ${PROJECT_NAME}..."
            COMMAND_EXPAND_LISTS
            VERBATIM)
    endforeach()

    get_property(ALL_OUTPUTS GLOBAL PROPERTY "TELOS_SHADER_OUTPUTS_${PROJECT_NAME}")
    foreach(OUTPUT_PATH IN LISTS SHADER_OUTPUTS)
        if(OUTPUT_PATH IN_LIST ALL_OUTPUTS)
            message(FATAL_ERROR
                "[Telos Shaders] Duplicate shader output declared by '${SHADER_NAME}'.")
        endif()
        list(APPEND ALL_OUTPUTS "${OUTPUT_PATH}")
    endforeach()
    set_property(GLOBAL PROPERTY "TELOS_SHADER_OUTPUTS_${PROJECT_NAME}" "${ALL_OUTPUTS}")
endfunction()

function(telos_generate_project_shader_cooking PROJECT_NAME OUTPUT_DIRECTORY)
    set(MANIFEST "${CMAKE_SOURCE_DIR}/${PROJECT_NAME}/Shaders/ShaderManifest.cmake")
    # Track the path even while absent so adding a manifest triggers CMake regeneration.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MANIFEST}")
    if(NOT EXISTS "${MANIFEST}")
        return()
    endif()

    telos_get_build_tool_for_capability(
        SHADER_COOKING TOOL_COMMAND TOOL_DEPENDENCIES TOOL_NAME TOOL_STAGE)

    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MANIFEST}")
    set_property(GLOBAL PROPERTY TELOS_ACTIVE_SHADER_PROJECT "${PROJECT_NAME}")
    set_property(GLOBAL PROPERTY TELOS_ACTIVE_SHADER_SOURCE_DIR
        "${CMAKE_SOURCE_DIR}/${PROJECT_NAME}/Shaders")
    set_property(GLOBAL PROPERTY TELOS_ACTIVE_SHADER_OUTPUT_DIR "${OUTPUT_DIRECTORY}")
    set_property(GLOBAL PROPERTY TELOS_ACTIVE_SHADER_TOOL_COMMAND "${TOOL_COMMAND}")
    set_property(GLOBAL PROPERTY TELOS_ACTIVE_SHADER_TOOL_DEPENDENCIES "${TOOL_DEPENDENCIES}")
    set_property(GLOBAL PROPERTY TELOS_ACTIVE_SHADER_MANIFEST "${MANIFEST}")
    set_property(GLOBAL PROPERTY "TELOS_SHADER_OUTPUTS_${PROJECT_NAME}" "")

    include("${MANIFEST}")
    get_property(SHADER_OUTPUTS GLOBAL PROPERTY "TELOS_SHADER_OUTPUTS_${PROJECT_NAME}")
    if(NOT SHADER_OUTPUTS)
        message(STATUS "[Telos Shaders] ${PROJECT_NAME} has a shader manifest but declares no shader entries.")
        return()
    endif()

    set(OPERATION_TARGET "${PROJECT_NAME}_CookShaders")
    add_custom_target("${OPERATION_TARGET}" DEPENDS ${SHADER_OUTPUTS})
    set_target_properties("${OPERATION_TARGET}" PROPERTIES
        FOLDER "Packaging"
        EXCLUDE_FROM_ALL TRUE)
    telos_register_build_stage_target(
        "${TOOL_STAGE}" "${TOOL_NAME}" "${OPERATION_TARGET}" "${PROJECT_NAME}")
endfunction()
