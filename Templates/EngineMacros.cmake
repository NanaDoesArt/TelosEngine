include("${CMAKE_CURRENT_LIST_DIR}/BootGraph.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Packaging.cmake")

# Resolve a host tool by its declared executable target. Source builds use
# the target directly; ordinary builds use the checked-in platform binary.
function(telos_get_host_tool TOOL_TARGET OUT_COMMAND OUT_DEPENDENCIES)
    if(TARGET "${TOOL_TARGET}")
        get_target_property(TOOL_TYPE "${TOOL_TARGET}" TYPE)
        if(NOT TOOL_TYPE STREQUAL "EXECUTABLE")
            message(FATAL_ERROR "[Telos] Host tool '${TOOL_TARGET}' must be an executable.")
        endif()
        set(${OUT_COMMAND} "$<TARGET_FILE:${TOOL_TARGET}>" PARENT_SCOPE)
        set(${OUT_DEPENDENCIES} "${TOOL_TARGET}" PARENT_SCOPE)
        return()
    endif()

    get_property(TOOL_PATH GLOBAL PROPERTY "TELOS_HOST_TOOL_${TOOL_TARGET}_PREBUILT_PATH")
    if(TOOL_PATH AND EXISTS "${TOOL_PATH}")
        set(${OUT_COMMAND} "${TOOL_PATH}" PARENT_SCOPE)
        set(${OUT_DEPENDENCIES} "${TOOL_PATH}" PARENT_SCOPE)
        return()
    endif()

    message(FATAL_ERROR
        "[Telos] Host tool '${TOOL_TARGET}' is unavailable. Enable "
        "TELOS_ENGINE_DEVELOPER to build its source project, or restore its "
        "checked-in platform distribution in BuildTools/.")
endfunction()

function(telos_orchestrate_workspace)
    set(TEMPLATE_DIR "${CMAKE_SOURCE_DIR}/Templates")
    set(BUILD_TOOLS_DIR "${CMAKE_SOURCE_DIR}/BuildTools")
    option(TELOS_ENGINE_DEVELOPER
        "Enable engine-developer tooling and build host tools from source (requires LLVM/Clang development files)" OFF)

    file(GLOB ROOT_ITEMS RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/*")
    set(DISCOVERED_PROJECTS "")
    set(HOST_TOOL_PROJECTS "")

    # Read project descriptors and resolve checked-in host-tool distributions.
    foreach(ITEM IN LISTS ROOT_ITEMS)
        set(ITEM_DIR "${CMAKE_SOURCE_DIR}/${ITEM}")
        if(NOT IS_DIRECTORY "${ITEM_DIR}" OR NOT EXISTS "${ITEM_DIR}/Target.cmake")
            continue()
        endif()
        list(APPEND DISCOVERED_PROJECTS "${ITEM}")

        set(TARGET_TYPE "LIBRARY")
        set(ENTRY_POINT_MODULE "")
        set(BAKED_IN_MODULES "")
        set(DEVELOPER_ONLY OFF)
        set(HOST_TOOL_TARGET "")
        include("${ITEM_DIR}/Target.cmake")

        if(HOST_TOOL_TARGET)
            if(NOT HOST_TOOL_TARGET MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
                message(FATAL_ERROR "[Telos] Project '${ITEM}' declares invalid HOST_TOOL_TARGET '${HOST_TOOL_TARGET}'.")
            endif()
            if(NOT DEVELOPER_ONLY)
                message(FATAL_ERROR "[Telos] Host-tool project '${ITEM}' must declare DEVELOPER_ONLY ON.")
            endif()
            get_property(DECLARING_PROJECT GLOBAL PROPERTY "TELOS_HOST_TOOL_${HOST_TOOL_TARGET}_PROJECT")
            if(DECLARING_PROJECT)
                message(FATAL_ERROR "[Telos] Host tool '${HOST_TOOL_TARGET}' is declared by both '${DECLARING_PROJECT}' and '${ITEM}'.")
            endif()
            set_property(GLOBAL PROPERTY "TELOS_HOST_TOOL_${HOST_TOOL_TARGET}_PROJECT" "${ITEM}")
            list(APPEND HOST_TOOL_PROJECTS "${ITEM}")

            if(NOT TELOS_ENGINE_DEVELOPER)
                set(TOOL_DISTRIBUTION "")
                foreach(CANDIDATE
                        "${BUILD_TOOLS_DIR}/${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}/${HOST_TOOL_TARGET}${CMAKE_EXECUTABLE_SUFFIX}"
                        "${BUILD_TOOLS_DIR}/${HOST_TOOL_TARGET}${CMAKE_EXECUTABLE_SUFFIX}")
                    if(EXISTS "${CANDIDATE}")
                        set(TOOL_DISTRIBUTION "${CANDIDATE}")
                        break()
                    endif()
                endforeach()
                if(NOT TOOL_DISTRIBUTION)
                    message(FATAL_ERROR
                        "[Telos] Checked-in host tool '${HOST_TOOL_TARGET}' is missing for "
                        "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}. This is an engine "
                        "distribution error. Enable TELOS_ENGINE_DEVELOPER only when building "
                        "engine-internal source projects.")
                endif()
                set_property(GLOBAL PROPERTY "TELOS_HOST_TOOL_${HOST_TOOL_TARGET}_PREBUILT_PATH" "${TOOL_DISTRIBUTION}")
                message(STATUS "[Telos] Using checked-in host tool ${HOST_TOOL_TARGET}: ${TOOL_DISTRIBUTION}")
            else()
                message(STATUS "[Telos] Building host tool '${HOST_TOOL_TARGET}' from its developer-only source project.")
            endif()
        endif()

        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_DEVELOPER_ONLY" "${DEVELOPER_ONLY}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_HOST_TOOL_TARGET" "${HOST_TOOL_TARGET}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_TARGET_TYPE" "${TARGET_TYPE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_ENTRY_POINT" "${ENTRY_POINT_MODULE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_BAKED_IN_MODULES" "${BAKED_IN_MODULES}")

        if(DEVELOPER_ONLY AND NOT TELOS_ENGINE_DEVELOPER)
            continue()
        endif()

        configure_file("${TEMPLATE_DIR}/ProjectTemplate.cmake" "${ITEM_DIR}/CMakeLists.txt" COPYONLY)
        if(NOT HOST_TOOL_TARGET)
            set(PROJECT_CONFIG_DIR "${ITEM_DIR}/Config")
            file(MAKE_DIRECTORY "${PROJECT_CONFIG_DIR}")
            if(NOT EXISTS "${PROJECT_CONFIG_DIR}/Engine.ini")
                configure_file("${TEMPLATE_DIR}/Config/Engine.ini" "${PROJECT_CONFIG_DIR}/Engine.ini" COPYONLY)
            endif()
        endif()
    endforeach()

    set_property(GLOBAL PROPERTY TELOS_DISCOVERED_PROJECTS "${DISCOVERED_PROJECTS}")

    # Host tools are ordinary executable projects, configured before runtime
    # projects so reflection generation can depend on their targets.
    if(TELOS_ENGINE_DEVELOPER)
        foreach(PROJ IN LISTS HOST_TOOL_PROJECTS)
            add_subdirectory("${PROJ}")
        endforeach()
    endif()

    set(DEVELOPER_PROJECTS "")
    set(RUNTIME_PROJECTS "")
    foreach(PROJ IN LISTS DISCOVERED_PROJECTS)
        get_property(IS_DEVELOPER_ONLY GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_DEVELOPER_ONLY")
        get_property(PROJECT_HOST_TOOL GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_HOST_TOOL_TARGET")
        if(PROJECT_HOST_TOOL)
            continue()
        elseif(IS_DEVELOPER_ONLY)
            if(TELOS_ENGINE_DEVELOPER)
                list(APPEND DEVELOPER_PROJECTS "${PROJ}")
            endif()
        else()
            list(APPEND RUNTIME_PROJECTS "${PROJ}")
        endif()
    endforeach()
    foreach(PROJ IN LISTS DEVELOPER_PROJECTS)
        add_subdirectory("${PROJ}")
    endforeach()
    foreach(PROJ IN LISTS RUNTIME_PROJECTS)
        add_subdirectory("${PROJ}")
    endforeach()

    # Runtime targets now expose their complete compile usage requirements.
    # Reflection invokes host executables as build processes, never as runtime
    # engine/application-loop participants.
    telos_generate_reflection_sources()

    foreach(PROJ IN LISTS RUNTIME_PROJECTS)
        telos_compute_project_baked_modules("${PROJ}")
    endforeach()
    telos_resolve_module_lifetime_policies()
    foreach(PROJ IN LISTS RUNTIME_PROJECTS)
        telos_package_project("${PROJ}")
    endforeach()
endfunction()
