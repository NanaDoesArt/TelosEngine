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

        if(TARGET "${DEP_TARGET}")
            get_property(DEP_PHASE GLOBAL PROPERTY "${DEP_TARGET}_PHASE")
            telos_phase_rank("${DEP_PHASE}" DEP_RANK)
            if(DEP_RANK GREATER MOD_RANK)
                message(FATAL_ERROR "[Telos] Boot phase inversion: '${TARGET_MOD}' (${MOD_PHASE}) depends on '${DEP_TARGET}' (${DEP_PHASE}), which loads later!")
            endif()
            telos_visit_module("${DEP_TARGET}")
        endif()
    endforeach()

    list(REMOVE_ITEM VISITING "${TARGET_MOD}")
    set_property(GLOBAL PROPERTY TELOS_VISITING "${VISITING}")
    set_property(GLOBAL APPEND PROPERTY TELOS_VISITED "${TARGET_MOD}")
    set_property(GLOBAL APPEND PROPERTY TELOS_CLOSURE_TARGETS "${TARGET_MOD}")
endfunction()

# Generates the cross-platform C++ boot manifest & main() entry point
function(telos_generate_launcher_stub PROJ SEED_MODULES OUT_STUB_PATH)
    set_property(GLOBAL PROPERTY TELOS_VISITED "")
    set_property(GLOBAL PROPERTY TELOS_VISITING "")
    set_property(GLOBAL PROPERTY TELOS_CLOSURE_TARGETS "")

    foreach(MOD_TARGET ${SEED_MODULES})
        telos_visit_module("${MOD_TARGET}")
    endforeach()

    get_property(CLOSURE_TARGETS GLOBAL PROPERTY TELOS_CLOSURE_TARGETS)
    set(SORTED_BOOT_MODULES "")

    foreach(PHASE PreDefault Default PostEngineInit)
        foreach(MOD_TARGET ${CLOSURE_TARGETS})
            get_property(MOD_PHASE GLOBAL PROPERTY "${MOD_TARGET}_PHASE")
            if(MOD_PHASE STREQUAL "${PHASE}")
                get_property(QUAL_NAME GLOBAL PROPERTY "${MOD_TARGET}_QUALIFIED_NAME")
                list(APPEND SORTED_BOOT_MODULES "\"${QUAL_NAME}\"")
            endif()
        endforeach()
    endforeach()

    string(REPLACE ";" ", " BOOT_ARRAY_STR "${SORTED_BOOT_MODULES}")
    set(STUB_FILE "${CMAKE_SOURCE_DIR}/Intermediate/Executable/${PROJ}.gen.cpp")

    file(CONFIGURE OUTPUT "${STUB_FILE}" @ONLY NEWLINE_STYLE UNIX CONTENT [=[
// Auto-generated dependency-sorted boot manifest & entry stub
#if defined(_WIN32)
  #define TELOS_EXPORT __declspec(dllexport)
  #define TELOS_IMPORT __declspec(dllimport)
#else
  #define TELOS_EXPORT __attribute__((visibility("default")))
  #define TELOS_IMPORT
#endif

extern "C" TELOS_EXPORT const char* GetTargetProjectName() { return "@PROJ@"; }
extern "C" TELOS_EXPORT const char* const* GetBootModules(int* OutCount)
{
    static const char* Modules[] = { @BOOT_ARRAY_STR@ };
    *OutCount = sizeof(Modules) / sizeof(Modules[0]);
    return Modules;
}
extern "C" TELOS_IMPORT int EngineMain(int argc, char* argv[]);

int main(int argc, char* argv[])
{
    return EngineMain(argc, argv);
}
]=])
    set(${OUT_STUB_PATH} "${STUB_FILE}" PARENT_SCOPE)
endfunction()