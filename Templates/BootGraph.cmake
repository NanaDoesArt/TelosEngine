function(telos_phase_rank PHASE OUT_RANK)
    if(PHASE STREQUAL "PreDefault")
        set(${OUT_RANK} 0 PARENT_SCOPE)
    elseif(PHASE STREQUAL "Default")
        set(${OUT_RANK} 1 PARENT_SCOPE)
    elseif(PHASE STREQUAL "PostEngineInit")
        set(${OUT_RANK} 2 PARENT_SCOPE)
    else()
        message(FATAL_ERROR "[Telos] Invalid LOADING_PHASE '${PHASE}'. Must be PreDefault, Default, or PostEngineInit.")
    endif()
endfunction()

# Recursive DFS with cycle detection, phase-order validation, and transitive closure collection
function(telos_visit_module TARGET_MOD)
    if(NOT TARGET "${TARGET_MOD}")
        return()
    endif()

    get_property(VISITING GLOBAL PROPERTY TELOS_VISITING)
    if("${TARGET_MOD}" IN_LIST VISITING)
        message(FATAL_ERROR "[Telos] Circular module dependency detected involving '${TARGET_MOD}'!")
    endif()

    get_property(VISITED GLOBAL PROPERTY TELOS_VISITED)
    if("${TARGET_MOD}" IN_LIST VISITED)
        return()
    endif()

    set_property(GLOBAL APPEND PROPERTY TELOS_VISITING "${TARGET_MOD}")

    get_property(MOD_PHASE GLOBAL PROPERTY "${TARGET_MOD}_PHASE")
    telos_phase_rank("${MOD_PHASE}" MOD_RANK)

    get_property(MOD_DEPS GLOBAL PROPERTY "${TARGET_MOD}_DEPS")
    get_property(MOD_RUNTIME_ONLY_DEPS GLOBAL PROPERTY "${TARGET_MOD}_RUNTIME_ONLY_DEPS")
    list(APPEND MOD_DEPS ${MOD_RUNTIME_ONLY_DEPS})
    list(REMOVE_DUPLICATES MOD_DEPS)

    foreach(DEP ${MOD_DEPS})
        if(NOT DEP)
            continue()
        endif()
        string(REPLACE "::" "_" DEP_TARGET "Module_${DEP}")
        if(NOT TARGET "${DEP_TARGET}")
            message(FATAL_ERROR
                    "[Telos] Module '${TARGET_MOD}' declares dependency '${DEP}', "
                    "but module target '${DEP_TARGET}' does not exist. Check the dependency name.")
        endif()

        get_property(DEP_PHASE GLOBAL PROPERTY "${DEP_TARGET}_PHASE")
        telos_phase_rank("${DEP_PHASE}" DEP_RANK)
        if(DEP_RANK GREATER MOD_RANK)
            message(FATAL_ERROR "[Telos] Boot phase inversion: '${TARGET_MOD}' (${MOD_PHASE}) depends on '${DEP_TARGET}' (${DEP_PHASE}), which loads later!")
        endif()
        telos_visit_module("${DEP_TARGET}")
    endforeach()

    list(REMOVE_ITEM VISITING "${TARGET_MOD}")
    set_property(GLOBAL PROPERTY TELOS_VISITING "${VISITING}")
    set_property(GLOBAL APPEND PROPERTY TELOS_VISITED "${TARGET_MOD}")
    set_property(GLOBAL APPEND PROPERTY TELOS_CLOSURE_TARGETS "${TARGET_MOD}")
endfunction()


# Resolve the executable's complete baked set before lifetime policies are finalized.
# The entry point and explicitly selected modules are baked, as are every native
# dependent of a baked provider. This prevents a dynamic DLL from importing a second
# copy of a module that is already linked into the host executable.
function(telos_compute_project_baked_modules PROJ)
    get_property(TARGET_TYPE GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_TARGET_TYPE")
    get_property(BAKED_IN_MODULES GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_BAKED_IN_MODULES")
    if(NOT TARGET_TYPE STREQUAL "EXECUTABLE")
        if(BAKED_IN_MODULES)
            message(FATAL_ERROR "[${PROJ}] BAKED_IN_MODULES is only supported for EXECUTABLE targets.")
        endif()
        return()
    endif()

    get_property(ENTRY_POINT_MODULE GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_ENTRY_POINT")
    get_property(PROJ_MODULES GLOBAL PROPERTY "${PROJ}_COMPILED_MODULES")

    if(NOT ENTRY_POINT_MODULE)
        message(FATAL_ERROR "[${PROJ}] Executable target has no ENTRY_POINT_MODULE.")
    endif()

    string(REPLACE "::" "_" ENTRY_TARGET "Module_${ENTRY_POINT_MODULE}")
    if(NOT TARGET "${ENTRY_TARGET}")
        message(FATAL_ERROR "[${PROJ}] Unknown entry-point module '${ENTRY_POINT_MODULE}'.")
    endif()

    set(SEED_MODULES ${PROJ_MODULES} "${ENTRY_TARGET}")
    set(BAKED_TARGETS "${ENTRY_TARGET}")
    foreach(BAKED_NAME IN LISTS BAKED_IN_MODULES)
        if(NOT BAKED_NAME)
            continue()
        endif()
        string(REPLACE "::" "_" BAKED_TARGET "Module_${BAKED_NAME}")
        if(NOT TARGET "${BAKED_TARGET}")
            message(FATAL_ERROR "[${PROJ}] BAKED_IN_MODULES contains unknown module '${BAKED_NAME}'.")
        endif()
        list(APPEND SEED_MODULES "${BAKED_TARGET}")
        list(APPEND BAKED_TARGETS "${BAKED_TARGET}")
    endforeach()
    list(REMOVE_DUPLICATES SEED_MODULES)
    list(REMOVE_DUPLICATES BAKED_TARGETS)

    set_property(GLOBAL PROPERTY TELOS_VISITED "")
    set_property(GLOBAL PROPERTY TELOS_VISITING "")
    set_property(GLOBAL PROPERTY TELOS_CLOSURE_TARGETS "")
    foreach(MOD_TARGET IN LISTS SEED_MODULES)
        telos_visit_module("${MOD_TARGET}")
    endforeach()
    get_property(CLOSURE_TARGETS GLOBAL PROPERTY TELOS_CLOSURE_TARGETS)

    set(CHANGED TRUE)
    while(CHANGED)
        set(CHANGED FALSE)
        foreach(CANDIDATE IN LISTS CLOSURE_TARGETS)
            if(CANDIDATE IN_LIST BAKED_TARGETS)
                continue()
            endif()
            get_property(NATIVE_DEPS GLOBAL PROPERTY "${CANDIDATE}_DEPS")
            foreach(DEP IN LISTS NATIVE_DEPS)
                if(NOT DEP)
                    continue()
                endif()
                string(REPLACE "::" "_" DEP_TARGET "Module_${DEP}")
                if(DEP_TARGET IN_LIST BAKED_TARGETS)
                    list(APPEND BAKED_TARGETS "${CANDIDATE}")
                    set(CHANGED TRUE)
                    break()
                endif()
            endforeach()
        endforeach()
        list(REMOVE_DUPLICATES BAKED_TARGETS)
    endwhile()

    set_property(GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_SEED_MODULES" "${SEED_MODULES}")
    set_property(GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_BOOT_CLOSURE_TARGETS" "${CLOSURE_TARGETS}")
    set_property(GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_BAKED_MODULE_TARGETS" "${BAKED_TARGETS}")
endfunction()

# Resolve lifetimes across dependencies that must remain available at runtime.
# A resident module pins both its native and runtime-only dependencies for the
# process lifetime. Reloadable/native-link constraints remain limited to native
# dependencies because runtime-only edges do not import symbols from the provider.
function(telos_resolve_module_lifetime_policies)
    get_property(MODULES GLOBAL PROPERTY TELOS_ALL_REGISTERED_MODULES)
    foreach(MODULE IN LISTS MODULES)
        get_property(DECLARED GLOBAL PROPERTY "${MODULE}_DECLARED_LIFETIME_POLICY")
        set_property(GLOBAL PROPERTY "${MODULE}_EFFECTIVE_LIFETIME_POLICY" "${DECLARED}")
    endforeach()

    # A baked module executes from the host executable and therefore remains resident
    # for the process lifetime. Promote its declared policy before dependency propagation.
    get_property(PROJECTS GLOBAL PROPERTY TELOS_DISCOVERED_PROJECTS)
    foreach(PROJ IN LISTS PROJECTS)
        get_property(TARGET_TYPE GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_TARGET_TYPE")
        if(NOT TARGET_TYPE STREQUAL "EXECUTABLE")
            continue()
        endif()
        get_property(BAKED_TARGETS GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_BAKED_MODULE_TARGETS")
        foreach(BAKED_TARGET IN LISTS BAKED_TARGETS)
            set_property(GLOBAL PROPERTY "${BAKED_TARGET}_EFFECTIVE_LIFETIME_POLICY" "Resident")
        endforeach()
    endforeach()

    # Propagate Resident through all runtime dependencies to a fixed point.
    # Runtime-only edges do not pin the OS image automatically, but a resident
    # consumer still requires the provider to remain available until process exit.
    set(CHANGED TRUE)
    while(CHANGED)
        set(CHANGED FALSE)
        foreach(MODULE IN LISTS MODULES)
            get_property(MODULE_POLICY GLOBAL PROPERTY "${MODULE}_EFFECTIVE_LIFETIME_POLICY")
            get_property(NATIVE_DEPS GLOBAL PROPERTY "${MODULE}_DEPS")
            get_property(RUNTIME_ONLY_DEPS GLOBAL PROPERTY "${MODULE}_RUNTIME_ONLY_DEPS")
            set(LIFETIME_DEPS ${NATIVE_DEPS} ${RUNTIME_ONLY_DEPS})
            foreach(DEP IN LISTS LIFETIME_DEPS)
                if(NOT DEP)
                    continue()
                endif()
                string(REPLACE "::" "_" DEP_TARGET "Module_${DEP}")
                if(NOT TARGET "${DEP_TARGET}")
                    message(FATAL_ERROR
                            "[Telos] Module '${MODULE}' declares runtime dependency '${DEP}', "
                            "but target '${DEP_TARGET}' does not exist.")
                endif()
                get_property(DEP_POLICY GLOBAL PROPERTY "${DEP_TARGET}_EFFECTIVE_LIFETIME_POLICY")

                if(MODULE_POLICY STREQUAL "Resident" AND NOT DEP_POLICY STREQUAL "Resident")
                    set_property(GLOBAL PROPERTY "${DEP_TARGET}_EFFECTIVE_LIFETIME_POLICY" "Resident")
                    message(STATUS "[Telos] Promoting '${DEP_TARGET}' from ${DEP_POLICY} to Resident "
                            "because runtime dependent '${MODULE}' is resident.")
                    set(CHANGED TRUE)
                elseif(MODULE_POLICY STREQUAL "Reloadable" AND DEP_POLICY STREQUAL "Unloadable" AND DEP IN_LIST NATIVE_DEPS)
                    message(FATAL_ERROR
                            "[Telos] Reloadable module '${MODULE}' natively depends on unloadable module "
                            "'${DEP_TARGET}'. Declare the dependency Reloadable too, or use an API-only "
                            "dependency if no DLL symbols are imported.")
                endif()
            endforeach()
        endforeach()
    endwhile()

    # The generated module wrapper reports this exact effective value at runtime.
    foreach(MODULE IN LISTS MODULES)
        get_property(EFFECTIVE GLOBAL PROPERTY "${MODULE}_EFFECTIVE_LIFETIME_POLICY")
        if(EFFECTIVE STREQUAL "Resident")
            set(POLICY_VALUE 1)
        elseif(EFFECTIVE STREQUAL "Unloadable")
            set(POLICY_VALUE 2)
        elseif(EFFECTIVE STREQUAL "Reloadable")
            set(POLICY_VALUE 3)
        else()
            message(FATAL_ERROR "[Telos] Failed to resolve lifetime policy for '${MODULE}'.")
        endif()
        target_compile_definitions(${MODULE} PRIVATE TELOS_MODULE_LIFETIME_POLICY_VALUE=${POLICY_VALUE})
    endforeach()
endfunction()

# Generates the cross-platform C++ boot manifest for the host executable
function(telos_generate_boot_manifest PROJ SEED_MODULES BAKED_MODULES OUT_MANIFEST_PATH)
    set_property(GLOBAL PROPERTY TELOS_VISITED "")
    set_property(GLOBAL PROPERTY TELOS_VISITING "")
    set_property(GLOBAL PROPERTY TELOS_CLOSURE_TARGETS "")

    foreach(MOD_TARGET ${SEED_MODULES})
        telos_visit_module("${MOD_TARGET}")
    endforeach()

    get_property(CLOSURE_TARGETS GLOBAL PROPERTY TELOS_CLOSURE_TARGETS)
    set(BOOT_MODULE_RECORDS "")
    set(BOOT_DEPENDENCY_ARRAYS_STR "")
    set(BOOT_API_DECLARATIONS "")
    set(BOOT_MODULE_INDEX 0)

    # Preserve direct runtime dependency edges in the host manifest. Both native
    # and runtime-only dependencies participate; interface-only dependencies do not.
    foreach(PHASE PreDefault Default PostEngineInit)
        foreach(MOD_TARGET ${CLOSURE_TARGETS})
            get_property(MOD_PHASE GLOBAL PROPERTY "${MOD_TARGET}_PHASE")
            if(NOT MOD_PHASE STREQUAL "${PHASE}")
                continue()
            endif()

            get_property(QUAL_NAME GLOBAL PROPERTY "${MOD_TARGET}_QUALIFIED_NAME")
            if(MOD_TARGET IN_LIST BAKED_MODULES)
                get_property(MODULE_ID_HEX GLOBAL PROPERTY "${MOD_TARGET}_MODULE_ID_HEX")
                if(NOT MODULE_ID_HEX)
                    message(FATAL_ERROR "[Telos] Baked module '${QUAL_NAME}' has no stable module identity.")
                endif()
                set(MODULE_API_SYMBOL "TelosGetModuleAPI_${MODULE_ID_HEX}")
                string(APPEND BOOT_API_DECLARATIONS
                    "extern \"C\" const FModuleAPIV1* TELOS_MODULE_CALL ${MODULE_API_SYMBOL}(uint32_t);\n")
                set(BUILTIN_API_POINTER "&${MODULE_API_SYMBOL}")
            else()
                set(BUILTIN_API_POINTER "nullptr")
            endif()
            get_property(MOD_DEPS GLOBAL PROPERTY "${MOD_TARGET}_DEPS")
            get_property(MOD_RUNTIME_ONLY_DEPS GLOBAL PROPERTY "${MOD_TARGET}_RUNTIME_ONLY_DEPS")
            list(APPEND MOD_DEPS ${MOD_RUNTIME_ONLY_DEPS})
            list(REMOVE_DUPLICATES MOD_DEPS)

            set(DEPENDENCY_LITERALS "")
            foreach(DEP IN LISTS MOD_DEPS)
                if(NOT DEP)
                    continue()
                endif()
                string(REPLACE "::" "_" DEP_TARGET "Module_${DEP}")
                get_property(DEP_QUAL_NAME GLOBAL PROPERTY "${DEP_TARGET}_QUALIFIED_NAME")
                if(NOT DEP_QUAL_NAME)
                    message(FATAL_ERROR
                            "[Telos] Cannot emit dependency '${DEP}' for module '${QUAL_NAME}': "
                            "its qualified module name was not registered.")
                endif()
                list(APPEND DEPENDENCY_LITERALS "\"${DEP_QUAL_NAME}\"")
            endforeach()

            list(LENGTH DEPENDENCY_LITERALS DEPENDENCY_COUNT)
            if(DEPENDENCY_COUNT GREATER 0)
                set(DEPENDENCY_ARRAY_NAME "ModuleDependencies_${BOOT_MODULE_INDEX}")
                string(REPLACE ";" ", " DEPENDENCY_ARRAY_VALUES "${DEPENDENCY_LITERALS}")
                # Do not store C++ declarations in a CMake list: semicolons are
                # CMake list separators and would be stripped when joining entries.
                string(APPEND BOOT_DEPENDENCY_ARRAYS_STR
                    "static const char* const ${DEPENDENCY_ARRAY_NAME}[] = { ${DEPENDENCY_ARRAY_VALUES} };\n")
                set(DEPENDENCY_POINTER "${DEPENDENCY_ARRAY_NAME}")
            else()
                set(DEPENDENCY_POINTER "nullptr")
            endif()

            list(APPEND BOOT_MODULE_RECORDS
                "{ \"${QUAL_NAME}\", ${DEPENDENCY_COUNT}, ${DEPENDENCY_POINTER}, ${BUILTIN_API_POINTER} }")
            math(EXPR BOOT_MODULE_INDEX "${BOOT_MODULE_INDEX} + 1")
        endforeach()
    endforeach()

    string(REPLACE ";" ",\n    " BOOT_MODULE_RECORDS_STR "${BOOT_MODULE_RECORDS}")
    file(MAKE_DIRECTORY "${CMAKE_SOURCE_DIR}/Intermediate/Executable")
    set(MANIFEST_FILE "${CMAKE_SOURCE_DIR}/Intermediate/Executable/${PROJ}.gen.cpp")

    file(CONFIGURE OUTPUT "${MANIFEST_FILE}" @ONLY NEWLINE_STYLE UNIX CONTENT [=[
// Auto-generated dependency-sorted boot manifest
#if defined(_WIN32)
  #define TELOS_EXPORT __declspec(dllexport)
#else
  #define TELOS_EXPORT __attribute__((visibility("default")))
#endif

extern "C" TELOS_EXPORT const char* GetTargetProjectName() { return "@PROJ@"; }
#include "Modules/BootGraph.h"
@BOOT_API_DECLARATIONS@

extern "C" TELOS_EXPORT const FBootGraph* GetBootGraph(std::uint32_t RequestedVersion)
{
    @BOOT_DEPENDENCY_ARRAYS_STR@
    static const FBootModule Modules[] = {
    @BOOT_MODULE_RECORDS_STR@
    };
    static const FBootGraph BootGraph{
        TELOS_BOOT_GRAPH_ABI_VERSION,
        static_cast<std::uint32_t>(sizeof(FBootGraph)),
        static_cast<std::int32_t>(sizeof(Modules) / sizeof(Modules[0])),
        Modules
    };
    return RequestedVersion == TELOS_BOOT_GRAPH_ABI_VERSION ? &BootGraph : nullptr;
}
]=])
    set(${OUT_MANIFEST_PATH} "${MANIFEST_FILE}" PARENT_SCOPE)
endfunction()