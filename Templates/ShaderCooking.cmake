include_guard(GLOBAL)

# A project declares Slang sources by placing them below Content/Shaders.
# Engine::Shaders discovers files and [shader(...)] entry points itself; CMake
# only creates one project-wide cook operation and tracks the source tree.
function(telos_generate_project_shader_cooking PROJECT_NAME OUTPUT_DIRECTORY)
    set(SHADER_SOURCE_DIRECTORY "${CMAKE_SOURCE_DIR}/${PROJECT_NAME}/Content/Shaders")
    file(GLOB_RECURSE SHADER_SOURCE_FILES
        CONFIGURE_DEPENDS
        LIST_DIRECTORIES false
        "${SHADER_SOURCE_DIRECTORY}/*.slang")
    if(NOT IS_DIRECTORY "${SHADER_SOURCE_DIRECTORY}")
        return()
    endif()

    # Configure-dependent globs notice additions/removals. A content-stable list
    # file is an explicit build dependency so removals also trigger a recook.
    string(REPLACE ";" "\n" SHADER_SOURCE_LIST_CONTENT "${SHADER_SOURCE_FILES}")
    set(SHADER_SOURCE_LIST_FILE
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.ShaderSources.txt")
    file(CONFIGURE
        OUTPUT "${SHADER_SOURCE_LIST_FILE}"
        CONTENT "${SHADER_SOURCE_LIST_CONTENT}\n"
        NEWLINE_STYLE UNIX)

    telos_get_build_tool_for_capability(
        SHADER_COOKING TOOL_COMMAND TOOL_DEPENDENCIES TOOL_NAME TOOL_STAGE)

    get_property(SHADER_BACKENDS GLOBAL PROPERTY
        "TELOS_PROJECT_${PROJECT_NAME}_SHADER_BACKENDS")
    if(NOT SHADER_BACKENDS)
        message(FATAL_ERROR
            "[Telos Shaders] Project '${PROJECT_NAME}' has shader sources but declares no shader backends.")
    endif()

    set(COOKED_SHADER_DIRECTORY "${OUTPUT_DIRECTORY}/Assets/Shaders")
    set(STAMP "${COOKED_SHADER_DIRECTORY}/.shadercook.stamp")
    set(DEPFILE "${COOKED_SHADER_DIRECTORY}/.shadercook.d")
    set(CATALOG "${COOKED_SHADER_DIRECTORY}/ShaderCatalog.json")

    set(COMMAND_ARGUMENTS
        --source-root "${SHADER_SOURCE_DIRECTORY}"
        --project-root "${CMAKE_SOURCE_DIR}/${PROJECT_NAME}"
        --output-root "${OUTPUT_DIRECTORY}"
        --depfile "${DEPFILE}"
        --stamp "${STAMP}")
    if(PROJECT_NAME STREQUAL "Engine")
        list(APPEND COMMAND_ARGUMENTS --source-prefix "Engine")
    endif()
    foreach(BACKEND IN LISTS SHADER_BACKENDS)
        list(APPEND COMMAND_ARGUMENTS --backend "${BACKEND}")
    endforeach()

    # A Slang compiler update invalidates all cooked outputs even when
    # source files are unchanged.
    if(WIN32)
        set(SLANG_COMPILER_NAME "slangc.exe")
    else()
        set(SLANG_COMPILER_NAME "slangc")
    endif()
    set(SLANG_COMPILER_PATH
        "${CMAKE_SOURCE_DIR}/BuildTools/${CMAKE_HOST_SYSTEM_NAME}-${CMAKE_HOST_SYSTEM_PROCESSOR}/${SLANG_COMPILER_NAME}")
    set(SHADER_COOK_DEPENDENCIES ${TOOL_DEPENDENCIES})
    if(EXISTS "${SLANG_COMPILER_PATH}")
        list(APPEND SHADER_COOK_DEPENDENCIES "${SLANG_COMPILER_PATH}")
    endif()

    add_custom_command(
        OUTPUT "${STAMP}"
        BYPRODUCTS "${CATALOG}"
        COMMAND "${TOOL_COMMAND}" ${COMMAND_ARGUMENTS}
        DEPENDS ${SHADER_COOK_DEPENDENCIES} ${SHADER_SOURCE_LIST_FILE} ${SHADER_SOURCE_FILES}
        DEPFILE "${DEPFILE}"
        COMMENT "Discovering and cooking project shaders for ${PROJECT_NAME}..."
        COMMAND_EXPAND_LISTS
        VERBATIM)

    set(OPERATION_TARGET "${PROJECT_NAME}_CookShaders")
    add_custom_target("${OPERATION_TARGET}" DEPENDS "${STAMP}")
    set_target_properties("${OPERATION_TARGET}" PROPERTIES
        FOLDER "Packaging"
        EXCLUDE_FROM_ALL TRUE)
    telos_register_build_stage_target(
        "${TOOL_STAGE}" "${TOOL_NAME}" "${OPERATION_TARGET}" "${PROJECT_NAME}")
endfunction()
