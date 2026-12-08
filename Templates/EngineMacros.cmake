include("${CMAKE_CURRENT_LIST_DIR}/BootGraph.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Packaging.cmake")

function(telos_orchestrate_workspace)
    set(TEMPLATE_DIR "${CMAKE_SOURCE_DIR}/Templates")
    file(GLOB ROOT_ITEMS RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/*")
    set(DISCOVERED_PROJECTS "")

    # 1. Discover explicitly declared projects (folders containing Target.cmake)
    foreach(ITEM ${ROOT_ITEMS})
        set(ITEM_DIR "${CMAKE_SOURCE_DIR}/${ITEM}")
        if(NOT IS_DIRECTORY "${ITEM_DIR}" OR NOT EXISTS "${ITEM_DIR}/Target.cmake")
            continue()
        endif()

        list(APPEND DISCOVERED_PROJECTS "${ITEM}")

        set(TARGET_TYPE "LIBRARY")
        set(ENTRY_POINT_MODULE "")
        set(BAKED_IN_MODULES "")
        include("${ITEM_DIR}/Target.cmake")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_TARGET_TYPE" "${TARGET_TYPE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_ENTRY_POINT" "${ENTRY_POINT_MODULE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_BAKED_IN_MODULES" "${BAKED_IN_MODULES}")

        # Generate project build files and seed a default config for new projects.
        # Never overwrite project-owned settings during subsequent CMake runs.
        configure_file("${TEMPLATE_DIR}/ProjectTemplate.cmake" "${ITEM_DIR}/CMakeLists.txt" COPYONLY)

        set(PROJECT_CONFIG_DIR "${ITEM_DIR}/Config")
        file(MAKE_DIRECTORY "${PROJECT_CONFIG_DIR}")
        set(DEFAULT_ENGINE_CONFIG "${PROJECT_CONFIG_DIR}/Engine.ini")
        if(NOT EXISTS "${DEFAULT_ENGINE_CONFIG}")
            configure_file(
                    "${TEMPLATE_DIR}/Config/Engine.ini"
                    "${DEFAULT_ENGINE_CONFIG}"
                    COPYONLY
            )
        endif()
    endforeach()

    set_property(GLOBAL PROPERTY TELOS_DISCOVERED_PROJECTS "${DISCOVERED_PROJECTS}")

    # 2. Configure all project subdirectories
    foreach(PROJ ${DISCOVERED_PROJECTS})
        add_subdirectory(${PROJ})
    endforeach()

    # Resolve each executable's baked set first so its members and their native
    # dependencies receive the correct process-resident lifetime policy.
    foreach(PROJ ${DISCOVERED_PROJECTS})
        telos_compute_project_baked_modules("${PROJ}")
    endforeach()

    # Resolve native image lifetime constraints after every module has registered metadata.
    telos_resolve_module_lifetime_policies()

    # 3. Assemble Executable & Library packaging targets
    foreach(PROJ ${DISCOVERED_PROJECTS})
        telos_package_project("${PROJ}")
    endforeach()
endfunction()
