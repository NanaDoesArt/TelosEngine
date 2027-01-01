include_guard(GLOBAL)

function(_telos_get_slang_compiler_path OUT_PATH)
    if(WIN32)
        set(SLANG_COMPILER_NAME "slangc.exe")
    else()
        set(SLANG_COMPILER_NAME "slangc")
    endif()
    set(${OUT_PATH}
        "${CMAKE_SOURCE_DIR}/BuildTools/${CMAKE_HOST_SYSTEM_NAME}-${CMAKE_HOST_SYSTEM_PROCESSOR}/${SLANG_COMPILER_NAME}"
        PARENT_SCOPE)
endfunction()

function(_telos_write_source_list_file OUTPUT_FILE FILES)
    string(REPLACE ";" "\n" LIST_CONTENT "${FILES}")
    file(CONFIGURE
        OUTPUT "${OUTPUT_FILE}"
        CONTENT "${LIST_CONTENT}\n"
        NEWLINE_STYLE UNIX)
endfunction()

# Cooks the built-in Engine shaders once per configuration into a shared
# intermediate staging directory. Every packaged runtime project merges these
# cooked artifacts into its own immutable Content/ archives.
function(telos_generate_engine_shader_cooking)
    set(ENGINE_NAME "Engine")
    set(SHADER_SOURCE_DIRECTORY "${CMAKE_SOURCE_DIR}/${ENGINE_NAME}/Content/Shaders")
    if(NOT IS_DIRECTORY "${SHADER_SOURCE_DIRECTORY}")
        return()
    endif()

    file(GLOB_RECURSE SHADER_SOURCE_FILES
        CONFIGURE_DEPENDS
        LIST_DIRECTORIES false
        "${SHADER_SOURCE_DIRECTORY}/*.slang")
    set(SHADER_SOURCE_LIST_FILE
        "${CMAKE_CURRENT_BINARY_DIR}/${ENGINE_NAME}.ShaderSources.txt")
    _telos_write_source_list_file(
        "${SHADER_SOURCE_LIST_FILE}" "${SHADER_SOURCE_FILES}")

    telos_get_build_tool_for_capability(
        SHADER_COOKING TOOL_COMMAND TOOL_DEPENDENCIES TOOL_NAME TOOL_STAGE)

    get_property(SHADER_BACKENDS GLOBAL PROPERTY
        "TELOS_PROJECT_${ENGINE_NAME}_SHADER_BACKENDS")
    if(NOT SHADER_BACKENDS)
        message(FATAL_ERROR
            "[Telos Shaders] Project '${ENGINE_NAME}' has shader sources but declares no shader backends.")
    endif()

    set(COOKED_SHADER_DIRECTORY
        "${CMAKE_SOURCE_DIR}/Intermediate/Packaging/$<CONFIG>/${ENGINE_NAME}/Shaders")
    set(STAMP "${COOKED_SHADER_DIRECTORY}/.shadercook.stamp")
    set(DEPFILE "${COOKED_SHADER_DIRECTORY}/.shadercook.d")
    set(CATALOG "${COOKED_SHADER_DIRECTORY}/ShaderCatalog.json")

    set(COMMAND_ARGUMENTS
        --source-root "${SHADER_SOURCE_DIRECTORY}"
        --project-root "${CMAKE_SOURCE_DIR}/${ENGINE_NAME}"
        --output-root "${CMAKE_SOURCE_DIR}/Intermediate/Packaging/$<CONFIG>/${ENGINE_NAME}"
        --cooked-output "${COOKED_SHADER_DIRECTORY}"
        --depfile "${DEPFILE}"
        --stamp "${STAMP}"
        --source-prefix "${ENGINE_NAME}")
    foreach(BACKEND IN LISTS SHADER_BACKENDS)
        list(APPEND COMMAND_ARGUMENTS --backend "${BACKEND}")
    endforeach()

    _telos_get_slang_compiler_path(SLANG_COMPILER_PATH)
    set(SHADER_COOK_DEPENDENCIES ${TOOL_DEPENDENCIES})
    if(EXISTS "${SLANG_COMPILER_PATH}")
        list(APPEND SHADER_COOK_DEPENDENCIES "${SLANG_COMPILER_PATH}")
    endif()

    add_custom_command(
        OUTPUT "${STAMP}"
        BYPRODUCTS "${CATALOG}"
        COMMAND "${TOOL_COMMAND}" ${COMMAND_ARGUMENTS}
        DEPENDS ${SHADER_COOK_DEPENDENCIES}
            "${SHADER_SOURCE_LIST_FILE}" ${SHADER_SOURCE_FILES}
        DEPFILE "${DEPFILE}"
        COMMENT "Cooking shared engine shaders..."
        COMMAND_EXPAND_LISTS
        VERBATIM)

    set(OPERATION_TARGET "${ENGINE_NAME}_CookShaders")
    add_custom_target("${OPERATION_TARGET}" DEPENDS "${STAMP}")
    set_target_properties("${OPERATION_TARGET}" PROPERTIES
        FOLDER "Packaging"
        EXCLUDE_FROM_ALL TRUE)
    telos_register_build_stage_target(
        "${TOOL_STAGE}" "${TOOL_NAME}" "${OPERATION_TARGET}" "${ENGINE_NAME}")

    set_property(GLOBAL PROPERTY
        TELOS_ENGINE_COOKED_SHADER_DIRECTORY "${COOKED_SHADER_DIRECTORY}")
    set_property(GLOBAL PROPERTY
        TELOS_ENGINE_COOKED_SHADER_STAMP "${STAMP}")
    set_property(GLOBAL PROPERTY
        TELOS_ENGINE_COOKED_SHADER_TARGET "${OPERATION_TARGET}")
endfunction()

# Cooks a runtime project's shaders into intermediate staging and builds the
# project's immutable packaged Content/ (flat .tpak archives + manifest +
# .tpackage). The project's loose source Content directory remains the
# authoritative editable development content.
function(telos_generate_project_content_packaging PROJECT_NAME OUTPUT_DIRECTORY)
    set(PROJECT_SOURCE_DIRECTORY "${CMAKE_SOURCE_DIR}/${PROJECT_NAME}")
    set(SOURCE_CONTENT_DIRECTORY "${PROJECT_SOURCE_DIRECTORY}/Content")
    set(SHADER_SOURCE_DIRECTORY "${SOURCE_CONTENT_DIRECTORY}/Shaders")

    if(IS_DIRECTORY "${SOURCE_CONTENT_DIRECTORY}")
        file(GLOB_RECURSE PROJECT_CONTENT_FILES
            CONFIGURE_DEPENDS
            LIST_DIRECTORIES false
            "${SOURCE_CONTENT_DIRECTORY}/*")
        file(GLOB_RECURSE SHADER_SOURCE_FILES
            LIST_DIRECTORIES false
            "${SHADER_SOURCE_DIRECTORY}/*.slang")
    else()
        set(PROJECT_CONTENT_FILES "")
        set(SHADER_SOURCE_FILES "")
    endif()

    set(PROJECT_CONTENT_LIST_FILE
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.ContentFiles.txt")
    _telos_write_source_list_file(
        "${PROJECT_CONTENT_LIST_FILE}" "${PROJECT_CONTENT_FILES}")

    telos_get_build_tool_for_capability(
        SHADER_COOKING TOOL_COMMAND TOOL_DEPENDENCIES TOOL_NAME TOOL_STAGE)

    get_property(SHADER_BACKENDS GLOBAL PROPERTY
        "TELOS_PROJECT_${PROJECT_NAME}_SHADER_BACKENDS")
    if(SHADER_SOURCE_FILES AND NOT SHADER_BACKENDS)
        message(FATAL_ERROR
            "[Telos Shaders] Project '${PROJECT_NAME}' has shader sources but declares no shader backends.")
    endif()
    if(NOT SHADER_BACKENDS)
        # Projects without shader sources still need a valid backend list for
        # the cooker's shared validation path.
        get_property(SHADER_BACKENDS GLOBAL PROPERTY
            "TELOS_PROJECT_Engine_SHADER_BACKENDS")
    endif()
    if(NOT SHADER_BACKENDS)
        message(FATAL_ERROR
            "[Telos Shaders] Project '${PROJECT_NAME}' cannot be packaged without shader backends.")
    endif()

    set(PACKAGING_INTERMEDIATE_DIRECTORY
        "${CMAKE_SOURCE_DIR}/Intermediate/Packaging/$<CONFIG>/${PROJECT_NAME}")
    set(COOKED_SHADER_DIRECTORY
        "${PACKAGING_INTERMEDIATE_DIRECTORY}/Shaders")
    set(STAMP "${COOKED_SHADER_DIRECTORY}/.shadercook.stamp")
    set(DEPFILE "${COOKED_SHADER_DIRECTORY}/.shadercook.d")
    set(MANIFEST "${OUTPUT_DIRECTORY}/Content/ContentManifest.json")

    set(COMMAND_ARGUMENTS
        --package
        --source-root "${SHADER_SOURCE_DIRECTORY}"
        --project-root "${PROJECT_SOURCE_DIRECTORY}"
        --output-root "${OUTPUT_DIRECTORY}"
        --cooked-output "${COOKED_SHADER_DIRECTORY}"
        --depfile "${DEPFILE}"
        --stamp "${STAMP}"
        --source-content "${SOURCE_CONTENT_DIRECTORY}"
        --project-name "${PROJECT_NAME}"
        --package-path "/Project")
    if(PROJECT_NAME STREQUAL "Engine")
        list(APPEND COMMAND_ARGUMENTS --source-prefix "Engine")
    endif()
    foreach(BACKEND IN LISTS SHADER_BACKENDS)
        list(APPEND COMMAND_ARGUMENTS --backend "${BACKEND}")
    endforeach()

    set(EXTRA_PACKAGE_DEPENDENCIES "")
    if(NOT PROJECT_NAME STREQUAL "Engine")
        get_property(ENGINE_COOKED_DIRECTORY GLOBAL PROPERTY
            TELOS_ENGINE_COOKED_SHADER_DIRECTORY)
        get_property(ENGINE_COOKED_STAMP GLOBAL PROPERTY
            TELOS_ENGINE_COOKED_SHADER_STAMP)
        get_property(ENGINE_COOKED_TARGET GLOBAL PROPERTY
            TELOS_ENGINE_COOKED_SHADER_TARGET)
        if(ENGINE_COOKED_DIRECTORY)
            list(APPEND COMMAND_ARGUMENTS
                --engine-cooked "${ENGINE_COOKED_DIRECTORY}")
        endif()
        if(ENGINE_COOKED_STAMP)
            list(APPEND EXTRA_PACKAGE_DEPENDENCIES "${ENGINE_COOKED_STAMP}")
        endif()
    endif()

    _telos_get_slang_compiler_path(SLANG_COMPILER_PATH)
    set(PACKAGE_DEPENDENCIES ${TOOL_DEPENDENCIES})
    if(EXISTS "${SLANG_COMPILER_PATH}")
        list(APPEND PACKAGE_DEPENDENCIES "${SLANG_COMPILER_PATH}")
    endif()
    if(EXTRA_PACKAGE_DEPENDENCIES)
        list(APPEND PACKAGE_DEPENDENCIES ${EXTRA_PACKAGE_DEPENDENCIES})
    endif()

    add_custom_command(
        OUTPUT "${MANIFEST}"
        COMMAND "${TOOL_COMMAND}" ${COMMAND_ARGUMENTS}
        DEPENDS ${PACKAGE_DEPENDENCIES}
            "${PROJECT_CONTENT_LIST_FILE}" ${PROJECT_CONTENT_FILES}
        DEPFILE "${DEPFILE}"
        COMMENT "Cooking shaders and packaging ${PROJECT_NAME} content..."
        COMMAND_EXPAND_LISTS
        VERBATIM)

    set(OPERATION_TARGET "${PROJECT_NAME}_PackageContent")
    add_custom_target("${OPERATION_TARGET}" DEPENDS "${MANIFEST}")
    set_target_properties("${OPERATION_TARGET}" PROPERTIES
        FOLDER "Packaging"
        EXCLUDE_FROM_ALL TRUE)

    # Package content after the project's runtime/config staging targets and
    # shared engine shader cook have been produced.
    foreach(STAGE_TARGET IN ITEMS
            "${PROJECT_NAME}_StageConfig" "${PROJECT_NAME}_StageRuntime")
        if(TARGET "${STAGE_TARGET}")
            add_dependencies("${OPERATION_TARGET}" "${STAGE_TARGET}")
        endif()
    endforeach()
    if(PROJECT_NAME STREQUAL "Engine")
        if(TARGET "Engine_CookShaders")
            add_dependencies("${OPERATION_TARGET}" "Engine_CookShaders")
        endif()
    elseif(ENGINE_COOKED_TARGET AND TARGET "${ENGINE_COOKED_TARGET}")
        add_dependencies("${OPERATION_TARGET}" "${ENGINE_COOKED_TARGET}")
    endif()

    telos_register_build_stage_target(
        "${TOOL_STAGE}" "${TOOL_NAME}" "${OPERATION_TARGET}" "${PROJECT_NAME}")
endfunction()
