function(telos_stage_project_content PROJ OUT_DIR)
    set(PROJECT_CONTENT_DIR "${CMAKE_SOURCE_DIR}/${PROJ}/Content")
    if(NOT IS_DIRECTORY "${PROJECT_CONTENT_DIR}")
        return()
    endif()

    # Track additions and removals through the configured source list. The
    # copy is a merge: runtime-created package descriptors/assets in the output
    # directory are not deleted when source content is incrementally restaged.
    file(GLOB_RECURSE PROJECT_CONTENT_FILES
        CONFIGURE_DEPENDS
        LIST_DIRECTORIES false
        "${PROJECT_CONTENT_DIR}/*")
    string(REPLACE ";" "\n" PROJECT_CONTENT_LIST_CONTENT "${PROJECT_CONTENT_FILES}")
    set(PROJECT_CONTENT_LIST_FILE
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJ}.ContentFiles.txt")
    file(CONFIGURE
        OUTPUT "${PROJECT_CONTENT_LIST_FILE}"
        CONTENT "${PROJECT_CONTENT_LIST_CONTENT}\n"
        NEWLINE_STYLE UNIX)

    set(CONTENT_STAGE_STAMP "${OUT_DIR}/.contentstage.stamp")
    add_custom_command(
        OUTPUT "${CONTENT_STAGE_STAMP}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${OUT_DIR}/Content"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${PROJECT_CONTENT_DIR}" "${OUT_DIR}/Content"
        COMMAND "${CMAKE_COMMAND}" -E touch "${CONTENT_STAGE_STAMP}"
        DEPENDS ${PROJECT_CONTENT_FILES} "${PROJECT_CONTENT_LIST_FILE}"
        COMMENT "Staging ${PROJ}/Content beside its runtime executable..."
        VERBATIM
    )

    set(CONTENT_STAGE_TARGET "${PROJ}_StageContent")
    add_custom_target("${CONTENT_STAGE_TARGET}" DEPENDS "${CONTENT_STAGE_STAMP}")
    set_target_properties("${CONTENT_STAGE_TARGET}" PROPERTIES FOLDER "Packaging")
    add_dependencies("${PROJ}" "${CONTENT_STAGE_TARGET}")
endfunction()

function(telos_stage_project_config PROJ OUT_DIR)
    set(PROJECT_CONFIG_DIR "${CMAKE_SOURCE_DIR}/${PROJ}/Config")
    if(NOT IS_DIRECTORY "${PROJECT_CONFIG_DIR}")
        return()
    endif()

    # Track config files as dependencies so edits/additions are staged without relinking.
    file(GLOB_RECURSE PROJECT_CONFIG_FILES CONFIGURE_DEPENDS
            "${PROJECT_CONFIG_DIR}/*")

    set(CONFIG_STAGE_TARGET "${PROJ}_StageConfig")
    add_custom_target(${CONFIG_STAGE_TARGET}
            COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}/Config"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${PROJECT_CONFIG_DIR}"
                    "${OUT_DIR}/Config"
            DEPENDS ${PROJECT_CONFIG_FILES}
            COMMENT "Staging ${PROJ}/Config next to its build output..."
            VERBATIM
    )
    set_target_properties(${CONFIG_STAGE_TARGET} PROPERTIES FOLDER "Packaging")
    add_dependencies(${PROJ} ${CONFIG_STAGE_TARGET})
endfunction()

function(telos_create_staging_target PROJ MODULE_TARGETS OUT_DIR)
    set(VALID_TARGETS ${MODULE_TARGETS})
    list(REMOVE_DUPLICATES VALID_TARGETS)

    set(COPY_COMMANDS "")
    foreach(MOD_TARGET IN LISTS VALID_TARGETS)
        if(NOT TARGET "${MOD_TARGET}")
            message(FATAL_ERROR "[Telos Packaging] Internal inconsistency: module target '${MOD_TARGET}' requested for '${PROJ}' does not exist!")
        endif()

        list(APPEND COPY_COMMANDS
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${MOD_TARGET}>" "${OUT_DIR}"
        )
    endforeach()

    if(VALID_TARGETS)
        set(RUNTIME_STAGE_TARGET "${PROJ}_StageRuntime")
        add_custom_target(${RUNTIME_STAGE_TARGET}
                COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}"
                ${COPY_COMMANDS}
                DEPENDS ${VALID_TARGETS}
                COMMENT "Staging dependency-complete runtime closure for ${PROJ}..."
                VERBATIM
        )
        set_target_properties(${RUNTIME_STAGE_TARGET} PROPERTIES FOLDER "Packaging")
        add_dependencies(${PROJ} ${RUNTIME_STAGE_TARGET})
    endif()
endfunction()

# Assembles a single EXECUTABLE or LIBRARY project target (both produce dependency-complete packages)

# Build a module's sources as part of one executable instead of as a shared image.
# The ordinary SHARED target is retained for other projects that still load it dynamically.
function(telos_create_baked_module_target PROJ MOD_TARGET OUT_TARGET)
    get_property(SOURCE_FILES GLOBAL PROPERTY "${MOD_TARGET}_SOURCE_FILES")
    get_property(HEADER_FILES GLOBAL PROPERTY "${MOD_TARGET}_HEADER_FILES")
    get_property(PRIVATE_DIR GLOBAL PROPERTY "${MOD_TARGET}_PRIVATE_DIR")
    get_property(MODULE_CORE_H GLOBAL PROPERTY "${MOD_TARGET}_MODULE_CORE_H")
    get_property(PRECOMPILE_HEADERS GLOBAL PROPERTY "${MOD_TARGET}_PRECOMPILE_HEADERS")
    get_property(PUBLIC_DEPS GLOBAL PROPERTY "${MOD_TARGET}_PUBLIC_DEPS")
    get_property(PRIVATE_DEPS GLOBAL PROPERTY "${MOD_TARGET}_PRIVATE_DEPS")
    get_property(PUBLIC_INTERFACE_DEPS GLOBAL PROPERTY "${MOD_TARGET}_PUBLIC_INTERFACE_DEPS")
    get_property(PRIVATE_INTERFACE_DEPS GLOBAL PROPERTY "${MOD_TARGET}_PRIVATE_INTERFACE_DEPS")
    get_property(PUBLIC_THIRD_PARTY GLOBAL PROPERTY "${MOD_TARGET}_PUBLIC_THIRD_PARTY")
    get_property(THIRD_PARTY GLOBAL PROPERTY "${MOD_TARGET}_THIRD_PARTY")
    get_property(API_TARGET GLOBAL PROPERTY "${MOD_TARGET}_API_TARGET")
    get_property(QUALIFIED_NAME GLOBAL PROPERTY "${MOD_TARGET}_QUALIFIED_NAME")
    get_property(MODULE_NAME GLOBAL PROPERTY "${MOD_TARGET}_MODULE_NAME")
    get_property(MODULE_PATH_NAME GLOBAL PROPERTY "${MOD_TARGET}_MODULE_PATH_NAME")
    get_property(MODULE_ID_HEX GLOBAL PROPERTY "${MOD_TARGET}_MODULE_ID_HEX")

    if(NOT SOURCE_FILES OR NOT API_TARGET OR NOT MODULE_ID_HEX)
        message(FATAL_ERROR "[Telos Packaging] Missing build metadata for baked module '${MOD_TARGET}'.")
    endif()

    set(BAKED_TARGET "${PROJ}_${MOD_TARGET}_Baked")
    set(MODULE_API_SYMBOL "TelosGetModuleAPI_${MODULE_ID_HEX}")
    add_library(${BAKED_TARGET} OBJECT ${SOURCE_FILES} ${HEADER_FILES})
    add_dependencies(${BAKED_TARGET} "${MOD_TARGET}_Reflection")

    # Preserve module-specific build definitions generated by the shared target
    # (notably its GenerateExportHeader export switch), while replacing the
    # ownership/lifetime context for this executable's built-in variant.
    get_target_property(ORIGINAL_COMPILE_OPTIONS ${MOD_TARGET} COMPILE_OPTIONS)
    if(ORIGINAL_COMPILE_OPTIONS)
        target_compile_options(${BAKED_TARGET} PRIVATE ${ORIGINAL_COMPILE_OPTIONS})
    endif()

    get_target_property(ORIGINAL_DEFINITIONS ${MOD_TARGET} COMPILE_DEFINITIONS)
    foreach(DEFINITION IN LISTS ORIGINAL_DEFINITIONS)
        if(DEFINITION MATCHES "^TELOS_CURRENT_MODULE_NAME=" OR
           DEFINITION MATCHES "^TELOS_CURRENT_MODULE_ID=" OR
           DEFINITION MATCHES "^TELOS_CURRENT_MODULE_PATH_NAME=" OR
           DEFINITION MATCHES "^TELOS_MODULE_LIFETIME_POLICY_VALUE=" OR
           DEFINITION STREQUAL "TELOS_MODULE_BUILTIN" OR
           DEFINITION MATCHES "^TELOS_MODULE_API_SYMBOL=")
            continue()
        endif()
        target_compile_definitions(${BAKED_TARGET} PRIVATE "${DEFINITION}")
    endforeach()

    target_compile_definitions(${BAKED_TARGET} PRIVATE
        TELOS_CURRENT_MODULE_NAME="${QUALIFIED_NAME}"
        TELOS_CURRENT_MODULE_ID=0x${MODULE_ID_HEX}ULL
        TELOS_CURRENT_MODULE_PATH_NAME="${MODULE_PATH_NAME}"
        TELOS_MODULE_LIFETIME_POLICY_VALUE=1
        TELOS_MODULE_BUILTIN=1
        TELOS_MODULE_API_SYMBOL=${MODULE_API_SYMBOL}
    )
    # Every baked module's public API is implemented in this executable. Mark
    # those API headers as exports when compiling every baked module; dependencies
    # that remain dynamic keep their normal dllimport declarations.
    get_property(PROJECT_BAKED_MODULES GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_BAKED_MODULE_TARGETS")
    foreach(BUILTIN_MODULE IN LISTS PROJECT_BAKED_MODULES)
        get_target_property(MODULE_EXPORT_SYMBOL ${BUILTIN_MODULE} DEFINE_SYMBOL)
        if(NOT MODULE_EXPORT_SYMBOL)
            set(MODULE_EXPORT_SYMBOL "${BUILTIN_MODULE}_EXPORTS")
        endif()
        target_compile_definitions(${BAKED_TARGET} PRIVATE "${MODULE_EXPORT_SYMBOL}=1")
    endforeach()
    get_property(ENTRY_POINT_MODULE GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_ENTRY_POINT")
    string(REPLACE "::" "_" ENTRY_POINT_TARGET "Module_${ENTRY_POINT_MODULE}")
    if(MOD_TARGET STREQUAL ENTRY_POINT_TARGET)
        target_compile_definitions(${BAKED_TARGET} PRIVATE TELOS_MODULE_DEFINE_ALLOCATORS=1)
    endif()
    target_include_directories(${BAKED_TARGET} PRIVATE "${PRIVATE_DIR}")
    target_compile_features(${BAKED_TARGET} PRIVATE cxx_std_20)
    target_link_libraries(${BAKED_TARGET} PRIVATE "${API_TARGET}")

    # Object variants consume dependency headers but do not link dependency DLLs
    # through their own target. The executable links only the resident native
    # dependency closure needed by the baked code.
    foreach(DEP IN LISTS PUBLIC_DEPS PRIVATE_DEPS PUBLIC_INTERFACE_DEPS PRIVATE_INTERFACE_DEPS)
        if(NOT DEP)
            continue()
        endif()
        string(REPLACE "::" "_" DEP_TARGET "Module_${DEP}")
        get_property(DEP_API_TARGET GLOBAL PROPERTY "${DEP_TARGET}_API_TARGET")
        if(NOT DEP_API_TARGET OR NOT TARGET "${DEP_API_TARGET}")
            message(FATAL_ERROR "[Telos Packaging] Baked module '${QUALIFIED_NAME}' cannot resolve API target for dependency '${DEP}'.")
        endif()
        target_link_libraries(${BAKED_TARGET} PRIVATE "${DEP_API_TARGET}")
    endforeach()

    if(PUBLIC_THIRD_PARTY)
        target_link_libraries(${BAKED_TARGET} PRIVATE ${PUBLIC_THIRD_PARTY})
    endif()
    if(THIRD_PARTY)
        target_link_libraries(${BAKED_TARGET} PRIVATE ${THIRD_PARTY})
    endif()

    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_precompile_headers(${BAKED_TARGET} PRIVATE "${MODULE_CORE_H}")
        if(PRECOMPILE_HEADERS)
            target_precompile_headers(${BAKED_TARGET} PRIVATE ${PRECOMPILE_HEADERS})
        endif()
    endif()

    set_target_properties(${BAKED_TARGET} PROPERTIES
        FOLDER "Modules"
        EXCLUDE_FROM_ALL TRUE
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    set(${OUT_TARGET} "${BAKED_TARGET}" PARENT_SCOPE)
endfunction()

# Add every native module dependency of baked code to the executable's link line.
# These dependencies are promoted to Resident by telos_resolve_module_lifetime_policies().
function(telos_collect_baked_link_dependencies BAKED_MODULES OUT_TARGETS)
    set(SCAN_MODULES ${BAKED_MODULES})
    set(LINK_TARGETS "")
    set(VISITED "")

    while(SCAN_MODULES)
        list(POP_FRONT SCAN_MODULES CURRENT)
        if(CURRENT IN_LIST VISITED)
            continue()
        endif()
        list(APPEND VISITED "${CURRENT}")

        get_property(NATIVE_DEPS GLOBAL PROPERTY "${CURRENT}_DEPS")
        foreach(DEP IN LISTS NATIVE_DEPS)
            if(NOT DEP)
                continue()
            endif()
            string(REPLACE "::" "_" DEP_TARGET "Module_${DEP}")
            if(NOT TARGET "${DEP_TARGET}")
                message(FATAL_ERROR "[Telos Packaging] Missing native dependency target '${DEP_TARGET}'.")
            endif()
            if(NOT DEP_TARGET IN_LIST BAKED_MODULES)
                list(APPEND LINK_TARGETS "${DEP_TARGET}")
            endif()
            list(APPEND SCAN_MODULES "${DEP_TARGET}")
        endforeach()
    endwhile()

    list(REMOVE_DUPLICATES LINK_TARGETS)
    set(${OUT_TARGETS} "${LINK_TARGETS}" PARENT_SCOPE)
endfunction()

function(telos_package_project PROJ)
    get_property(TARGET_TYPE GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_TARGET_TYPE")
    get_property(ENTRY_POINT_MODULE GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_ENTRY_POINT")
    get_property(BAKED_IN_MODULES GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_BAKED_IN_MODULES")
    get_property(PROJ_MODULES GLOBAL PROPERTY "${PROJ}_COMPILED_MODULES")
    set(PROJ_OUT_DIR "${CMAKE_SOURCE_DIR}/Build/Binaries/$<CONFIG>/${PROJ}")

    if(TARGET_TYPE STREQUAL "EXECUTABLE")
        message(STATUS "[Engine Packaging] Assembling executable target: ${PROJ}")

        if(NOT ENTRY_POINT_MODULE)
            message(FATAL_ERROR "[${PROJ}] TARGET_TYPE is EXECUTABLE but ENTRY_POINT_MODULE is not set in ${PROJ}/Target.cmake")
        endif()

        string(REPLACE "::" "_" ENTRY_TARGET "Module_${ENTRY_POINT_MODULE}")
        if(NOT TARGET "${ENTRY_TARGET}")
            message(FATAL_ERROR "[${PROJ}] ENTRY_POINT_MODULE '${ENTRY_POINT_MODULE}' (${ENTRY_TARGET}) does not exist!")
        endif()

        get_property(SEED_MODULES GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_SEED_MODULES")
        get_property(BAKED_MODULE_TARGETS GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_BAKED_MODULE_TARGETS")
        if(NOT BAKED_MODULE_TARGETS OR NOT ENTRY_TARGET IN_LIST BAKED_MODULE_TARGETS)
            message(FATAL_ERROR "[${PROJ}] Executable baked module closure was not computed.")
        endif()

        # Regenerate the manifest now that every baked module is known.
        telos_generate_boot_manifest("${PROJ}" "${SEED_MODULES}" "${BAKED_MODULE_TARGETS}" BOOT_MANIFEST_SOURCE)
        get_property(CLOSURE_TARGETS GLOBAL PROPERTY TELOS_CLOSURE_TARGETS)

        set(BAKED_OBJECT_TARGETS "")
        set(DYNAMIC_TARGETS "")
        foreach(MOD_TARGET IN LISTS CLOSURE_TARGETS)
            if(MOD_TARGET IN_LIST BAKED_MODULE_TARGETS)
                telos_create_baked_module_target("${PROJ}" "${MOD_TARGET}" BAKED_OBJECT_TARGET)
                list(APPEND BAKED_OBJECT_TARGETS "${BAKED_OBJECT_TARGET}")
            else()
                list(APPEND DYNAMIC_TARGETS "${MOD_TARGET}")
            endif()
        endforeach()

        # Assert the reverse-closure invariant before creating any link edges.
        foreach(MOD_TARGET IN LISTS DYNAMIC_TARGETS)
            get_property(NATIVE_DEPS GLOBAL PROPERTY "${MOD_TARGET}_DEPS")
            foreach(DEP IN LISTS NATIVE_DEPS)
                if(NOT DEP)
                    continue()
                endif()
                string(REPLACE "::" "_" DEP_TARGET "Module_${DEP}")
                if(DEP_TARGET IN_LIST BAKED_MODULE_TARGETS)
                    message(FATAL_ERROR "[${PROJ}] Dynamic module '${MOD_TARGET}' still natively depends on baked module '${DEP_TARGET}'.")
                endif()
            endforeach()
        endforeach()

        telos_collect_baked_link_dependencies("${BAKED_MODULE_TARGETS}" BAKED_LINK_DEPENDENCIES)

        set(BAKED_THIRD_PARTY_DEPENDENCIES "")
        foreach(MOD_TARGET IN LISTS BAKED_MODULE_TARGETS)
            get_property(MOD_PUBLIC_THIRD_PARTY GLOBAL PROPERTY "${MOD_TARGET}_PUBLIC_THIRD_PARTY")
            get_property(MOD_PRIVATE_THIRD_PARTY GLOBAL PROPERTY "${MOD_TARGET}_THIRD_PARTY")
            list(APPEND BAKED_THIRD_PARTY_DEPENDENCIES
                ${MOD_PUBLIC_THIRD_PARTY} ${MOD_PRIVATE_THIRD_PARTY})
        endforeach()
        list(REMOVE_DUPLICATES BAKED_THIRD_PARTY_DEPENDENCIES)

        add_executable(${PROJ} "${BOOT_MANIFEST_SOURCE}")
        foreach(BUILTIN_MODULE IN LISTS BAKED_MODULE_TARGETS)
            get_target_property(MODULE_EXPORT_SYMBOL ${BUILTIN_MODULE} DEFINE_SYMBOL)
            if(NOT MODULE_EXPORT_SYMBOL)
                set(MODULE_EXPORT_SYMBOL "${BUILTIN_MODULE}_EXPORTS")
            endif()
            target_compile_definitions(${PROJ} PRIVATE "${MODULE_EXPORT_SYMBOL}=1")
        endforeach()
        target_link_libraries(${PROJ} PRIVATE
            Engine::CoreAPI
            ${BAKED_LINK_DEPENDENCIES}
            ${BAKED_THIRD_PARTY_DEPENDENCIES})

        # Inject object-library outputs explicitly. This is the portable CMake
        # 3.21+ form for object libraries and avoids treating them as ordinary
        # link dependencies in multi-config IDE generators.
        foreach(BAKED_OBJECT_TARGET IN LISTS BAKED_OBJECT_TARGETS)
            target_sources(${PROJ} PRIVATE
                "$<TARGET_OBJECTS:${BAKED_OBJECT_TARGET}>")
        endforeach()

        if(NOT WIN32)
            set_target_properties(${PROJ} PROPERTIES ENABLE_EXPORTS ON)
        endif()

        add_dependencies(${PROJ} ${DYNAMIC_TARGETS} ${BAKED_OBJECT_TARGETS})
        if(DYNAMIC_TARGETS)
            telos_create_staging_target("${PROJ}" "${DYNAMIC_TARGETS}" "${PROJ_OUT_DIR}")
        endif()

        set_target_properties(${PROJ} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${PROJ_OUT_DIR}"
            RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/Build/Binaries/Debug/${PROJ}"
            RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/Build/Binaries/Release/${PROJ}"
            RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_SOURCE_DIR}/Build/Binaries/RelWithDebInfo/${PROJ}"
            RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_SOURCE_DIR}/Build/Binaries/MinSizeRel/${PROJ}"
            VS_DEBUGGER_WORKING_DIRECTORY "${PROJ_OUT_DIR}"
        )

    elseif(TARGET_TYPE STREQUAL "LIBRARY")
        message(STATUS "[Engine Packaging] Assembling self-contained library package target: ${PROJ}")
        add_custom_target(${PROJ})

        set_property(GLOBAL PROPERTY TELOS_VISITED "")
        set_property(GLOBAL PROPERTY TELOS_VISITING "")
        set_property(GLOBAL PROPERTY TELOS_CLOSURE_TARGETS "")
        foreach(MOD_TARGET ${PROJ_MODULES})
            telos_visit_module("${MOD_TARGET}")
        endforeach()
        get_property(CLOSURE_TARGETS GLOBAL PROPERTY TELOS_CLOSURE_TARGETS)

        if(CLOSURE_TARGETS)
            add_dependencies(${PROJ} ${CLOSURE_TARGETS})
            telos_create_staging_target("${PROJ}" "${CLOSURE_TARGETS}" "${PROJ_OUT_DIR}")
        endif()
    else()
        message(FATAL_ERROR "[${PROJ}] Unknown TARGET_TYPE '${TARGET_TYPE}' in ${PROJ}/Target.cmake (use EXECUTABLE or LIBRARY)")
    endif()

    # Every project owns its config, regardless of whether it packages an executable
    # or a library. This keeps Editor and Game settings independent.
    telos_stage_project_config("${PROJ}" "${PROJ_OUT_DIR}")
    if(TARGET_TYPE STREQUAL "EXECUTABLE" OR PROJ STREQUAL "Engine")
        telos_stage_project_content("${PROJ}" "${PROJ_OUT_DIR}")
    endif()
endfunction()