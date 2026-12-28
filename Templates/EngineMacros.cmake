include("${CMAKE_CURRENT_LIST_DIR}/BootGraph.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Packaging.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ProjectDescriptor.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ShaderCooking.cmake")

# Resolve a build tool from either its developer-built target or its
# checked-in platform distribution.
function(telos_get_build_tool BUILD_TOOL_NAME OUT_COMMAND OUT_DEPENDENCIES OUT_STAGE)
    if(TARGET "${BUILD_TOOL_NAME}")
        get_target_property(TOOL_TYPE "${BUILD_TOOL_NAME}" TYPE)
        if(NOT TOOL_TYPE STREQUAL "EXECUTABLE")
            message(FATAL_ERROR "[Telos] Build tool '${BUILD_TOOL_NAME}' must be an executable.")
        endif()
        set(${OUT_COMMAND} "$<TARGET_FILE:${BUILD_TOOL_NAME}>" PARENT_SCOPE)
        set(${OUT_DEPENDENCIES} "${BUILD_TOOL_NAME}" PARENT_SCOPE)
        get_property(TOOL_STAGE GLOBAL PROPERTY "TELOS_BUILD_TOOL_${BUILD_TOOL_NAME}_STAGE")
        set(${OUT_STAGE} "${TOOL_STAGE}" PARENT_SCOPE)
        return()
    endif()
    get_property(TOOL_PATH GLOBAL PROPERTY "TELOS_BUILD_TOOL_${BUILD_TOOL_NAME}_PREBUILT_PATH")
    if(TOOL_PATH AND EXISTS "${TOOL_PATH}")
        set(${OUT_COMMAND} "${TOOL_PATH}" PARENT_SCOPE)
        set(${OUT_DEPENDENCIES} "${TOOL_PATH}" PARENT_SCOPE)
        get_property(TOOL_STAGE GLOBAL PROPERTY "TELOS_BUILD_TOOL_${BUILD_TOOL_NAME}_STAGE")
        set(${OUT_STAGE} "${TOOL_STAGE}" PARENT_SCOPE)
        return()
    endif()
    message(FATAL_ERROR
        "[Telos] Build tool '${BUILD_TOOL_NAME}' is unavailable. Enable "
        "TELOS_ENGINE_DEVELOPER to build its developer-only source project, or "
        "restore its platform distribution in BuildTools/.")
endfunction()

function(telos_get_build_tool_for_capability CAPABILITY OUT_COMMAND OUT_DEPENDENCIES OUT_BUILD_TOOL_NAME OUT_STAGE)
    get_property(BUILD_TOOL_NAME GLOBAL PROPERTY "TELOS_BUILD_TOOL_CAPABILITY_${CAPABILITY}_PROJECT")
    if(NOT BUILD_TOOL_NAME)
        message(FATAL_ERROR "[Telos] No build tool provides capability '${CAPABILITY}'.")
    endif()
    telos_get_build_tool("${BUILD_TOOL_NAME}" TOOL_COMMAND TOOL_DEPENDENCIES TOOL_STAGE)
    set(${OUT_COMMAND} "${TOOL_COMMAND}" PARENT_SCOPE)
    set(${OUT_DEPENDENCIES} "${TOOL_DEPENDENCIES}" PARENT_SCOPE)
    set(${OUT_BUILD_TOOL_NAME} "${BUILD_TOOL_NAME}" PARENT_SCOPE)
    set(${OUT_STAGE} "${TOOL_STAGE}" PARENT_SCOPE)
endfunction()

function(telos_register_build_stage_target STAGE BUILD_TOOL_NAME OPERATION_TARGET OWNER_TARGET)
    if(NOT STAGE MATCHES "^[A-Z][A-Z0-9_]*$")
        message(FATAL_ERROR "[Telos] Invalid build stage '${STAGE}'.")
    endif()
    if(NOT TARGET "${OPERATION_TARGET}" OR NOT TARGET "${OWNER_TARGET}")
        message(FATAL_ERROR
            "[Telos] Build-stage operation '${OPERATION_TARGET}' and owner '${OWNER_TARGET}' "
            "must both be existing CMake targets.")
    endif()
    get_property(DECLARED_STAGES GLOBAL PROPERTY TELOS_DECLARED_BUILD_STAGES)
    get_property(TOOL_STAGE GLOBAL PROPERTY "TELOS_BUILD_TOOL_${BUILD_TOOL_NAME}_STAGE")
    if(NOT STAGE IN_LIST DECLARED_STAGES OR NOT TOOL_STAGE)
        message(FATAL_ERROR "[Telos] Build tool '${BUILD_TOOL_NAME}' has no declared build stage.")
    endif()
    if(NOT "${TOOL_STAGE}" STREQUAL "${STAGE}")
        message(FATAL_ERROR
            "[Telos] Build operation '${OPERATION_TARGET}' was assigned to '${STAGE}', "
            "but build tool '${BUILD_TOOL_NAME}' declares '${TOOL_STAGE}'.")
    endif()
    set_property(GLOBAL APPEND PROPERTY "TELOS_BUILD_STAGE_${STAGE}_OWNERS" "${OWNER_TARGET}")
    set_property(GLOBAL APPEND PROPERTY
        "TELOS_BUILD_STAGE_${STAGE}_OWNER_${OWNER_TARGET}_TOOLS" "${BUILD_TOOL_NAME}")
    set_property(GLOBAL APPEND PROPERTY
        "TELOS_BUILD_STAGE_${STAGE}_OWNER_${OWNER_TARGET}_TOOL_${BUILD_TOOL_NAME}_OPERATIONS"
        "${OPERATION_TARGET}")
endfunction()

function(telos_finalize_build_stages)
    get_property(DECLARED_STAGES GLOBAL PROPERTY TELOS_DECLARED_BUILD_STAGES)
    foreach(STAGE IN LISTS DECLARED_STAGES)
        get_property(STAGE_OWNERS GLOBAL PROPERTY "TELOS_BUILD_STAGE_${STAGE}_OWNERS")
        if(NOT STAGE_OWNERS)
            continue()
        endif()
        list(REMOVE_DUPLICATES STAGE_OWNERS)

        set(STAGE_TARGET "TelosBuildStage_${STAGE}")
        add_custom_target("${STAGE_TARGET}")
        set_target_properties("${STAGE_TARGET}" PROPERTIES FOLDER "BuildTools")
        foreach(OWNER_TARGET IN LISTS STAGE_OWNERS)
            set(OWNER_STAGE_TARGET "TelosBuildStage_${STAGE}_${OWNER_TARGET}")
            add_custom_target("${OWNER_STAGE_TARGET}")
            set_target_properties("${OWNER_STAGE_TARGET}" PROPERTIES FOLDER "BuildTools")
            get_property(STAGE_TOOLS GLOBAL PROPERTY
                "TELOS_BUILD_STAGE_${STAGE}_OWNER_${OWNER_TARGET}_TOOLS")
            list(REMOVE_DUPLICATES STAGE_TOOLS)
            list(SORT STAGE_TOOLS)
            set(PREVIOUS_TOOL_TARGET "")
            foreach(BUILD_TOOL_NAME IN LISTS STAGE_TOOLS)
                set(TOOL_STAGE_TARGET
                    "TelosBuildStage_${STAGE}_${OWNER_TARGET}_${BUILD_TOOL_NAME}")
                add_custom_target("${TOOL_STAGE_TARGET}")
                set_target_properties("${TOOL_STAGE_TARGET}" PROPERTIES FOLDER "BuildTools")
                get_property(OPERATIONS GLOBAL PROPERTY
                    "TELOS_BUILD_STAGE_${STAGE}_OWNER_${OWNER_TARGET}_TOOL_${BUILD_TOOL_NAME}_OPERATIONS")
                list(REMOVE_DUPLICATES OPERATIONS)
                foreach(OPERATION IN LISTS OPERATIONS)
                    add_dependencies("${TOOL_STAGE_TARGET}" "${OPERATION}")
                endforeach()
                if(PREVIOUS_TOOL_TARGET)
                    add_dependencies("${TOOL_STAGE_TARGET}" "${PREVIOUS_TOOL_TARGET}")
                endif()
                set(PREVIOUS_TOOL_TARGET "${TOOL_STAGE_TARGET}")
            endforeach()
            if(PREVIOUS_TOOL_TARGET)
                add_dependencies("${OWNER_STAGE_TARGET}" "${PREVIOUS_TOOL_TARGET}")
            endif()
            add_dependencies("${OWNER_TARGET}" "${OWNER_STAGE_TARGET}")
            add_dependencies("${STAGE_TARGET}" "${OWNER_STAGE_TARGET}")
        endforeach()
    endforeach()
endfunction()


function(_telos_collect_reflection_interface TargetName Includes Definitions Visited
        OutIncludes OutDefinitions OutVisited)
    if(NOT TARGET "${TargetName}" OR TargetName IN_LIST Visited)
        set(${OutIncludes} "${Includes}" PARENT_SCOPE)
        set(${OutDefinitions} "${Definitions}" PARENT_SCOPE)
        set(${OutVisited} "${Visited}" PARENT_SCOPE)
        return()
    endif()
    list(APPEND Visited "${TargetName}")
    foreach(PropertyName INTERFACE_INCLUDE_DIRECTORIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
        get_target_property(TargetValues "${TargetName}" ${PropertyName})
        if(TargetValues AND NOT TargetValues STREQUAL "TargetValues-NOTFOUND")
            foreach(Value IN LISTS TargetValues)
                if(Value MATCHES "\\$<")
                    list(APPEND Includes "$<TARGET_GENEX_EVAL:${TargetName},${Value}>")
                else()
                    list(APPEND Includes "${Value}")
                endif()
            endforeach()
        endif()
    endforeach()
    get_target_property(TargetDefinitions "${TargetName}" INTERFACE_COMPILE_DEFINITIONS)
    if(TargetDefinitions AND NOT TargetDefinitions STREQUAL "TargetDefinitions-NOTFOUND")
        foreach(Value IN LISTS TargetDefinitions)
            if(Value MATCHES "\\$<")
                list(APPEND Definitions "$<TARGET_GENEX_EVAL:${TargetName},${Value}>")
            else()
                list(APPEND Definitions "${Value}")
            endif()
        endforeach()
    endif()
    get_target_property(Dependencies "${TargetName}" INTERFACE_LINK_LIBRARIES)
    if(Dependencies AND NOT Dependencies STREQUAL "Dependencies-NOTFOUND")
        foreach(Dependency IN LISTS Dependencies)
            if(TARGET "${Dependency}")
                _telos_collect_reflection_interface(
                    "${Dependency}" "${Includes}" "${Definitions}" "${Visited}"
                    ChildIncludes ChildDefinitions ChildVisited)
                set(Includes "${ChildIncludes}")
                set(Definitions "${ChildDefinitions}")
                set(Visited "${ChildVisited}")
            endif()
        endforeach()
    endif()
    list(REMOVE_DUPLICATES Includes)
    list(REMOVE_DUPLICATES Definitions)
    list(REMOVE_DUPLICATES Visited)
    set(${OutIncludes} "${Includes}" PARENT_SCOPE)
    set(${OutDefinitions} "${Definitions}" PARENT_SCOPE)
    set(${OutVisited} "${Visited}" PARENT_SCOPE)
endfunction()

function(_telos_seed_reflection_sidecar Sidecar Configuration)
    string(REPLACE "$<CONFIG>" "${Configuration}" ConcreteSidecar "${Sidecar}")
    if(EXISTS "${ConcreteSidecar}")
        return()
    endif()
    get_filename_component(SidecarDirectory "${ConcreteSidecar}" DIRECTORY)
    file(MAKE_DIRECTORY "${SidecarDirectory}")
    file(WRITE "${ConcreteSidecar}"
        "// Temporary bootstrap until the reflection pre-build generates this file.\n"
        "#ifdef GENERATED\n#undef GENERATED\n#endif\n"
        "#define GENERATED()\n")
endfunction()

function(telos_generate_reflection_sources)
    telos_get_build_tool_for_capability(REFLECTION ReflectionToolCommand ReflectionToolDependencies ReflectionBuildTool ReflectionBuildStage)

    get_property(Modules GLOBAL PROPERTY TELOS_ALL_REGISTERED_MODULES)

    # Reflection parses headers in isolation without the module's export macro
    # state. Treat every module's API macro as the local (non-exported) build
    # case so Clang does not apply dllimport/dllimport-member diagnostics to
    # Windows export headers while parsing reflected declarations.
    set(ReflectionStaticDefinitions "")
    foreach(RegisteredModule IN LISTS Modules)
        get_property(RegisteredName GLOBAL PROPERTY "${RegisteredModule}_REFLECTION_NAME")
        if(RegisteredName)
            string(TOUPPER "${RegisteredName}" RegisteredNameUpper)
            list(APPEND ReflectionStaticDefinitions "MODULE_${RegisteredNameUpper}_STATIC_DEFINE")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES ReflectionStaticDefinitions)

    foreach(ModuleTarget IN LISTS Modules)
        get_property(Headers GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_HEADERS")
        get_property(Output GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_SOURCE")
        get_property(ModuleName GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_NAME")
        if(NOT Output)
            message(FATAL_ERROR "[Telos] Missing reflection output for ${ModuleTarget}.")
        endif()

        get_target_property(IncludeDirs "${ModuleTarget}" INCLUDE_DIRECTORIES)
        get_target_property(CompileDefinitions "${ModuleTarget}" COMPILE_DEFINITIONS)
        if(NOT IncludeDirs OR IncludeDirs STREQUAL "IncludeDirs-NOTFOUND")
            set(IncludeDirs "")
        endif()
        if(NOT CompileDefinitions OR CompileDefinitions STREQUAL "CompileDefinitions-NOTFOUND")
            set(CompileDefinitions "")
        endif()


        get_target_property(LinkedTargets "${ModuleTarget}" LINK_LIBRARIES)
        set(VisitedTargets "")
        set(DependencyIncludes "")
        set(DependencyDefinitions "")
        if(LinkedTargets AND NOT LinkedTargets STREQUAL "LinkedTargets-NOTFOUND")
            foreach(LinkedTarget IN LISTS LinkedTargets)
                if(TARGET "${LinkedTarget}")
                    _telos_collect_reflection_interface(
                        "${LinkedTarget}" "${DependencyIncludes}" "${DependencyDefinitions}"
                        "${VisitedTargets}" NextIncludes NextDefinitions NextVisited)
                    set(DependencyIncludes "${NextIncludes}")
                    set(DependencyDefinitions "${NextDefinitions}")
                    set(VisitedTargets "${NextVisited}")
                endif()
            endforeach()
        endif()

        list(APPEND IncludeDirs ${DependencyIncludes})
        list(APPEND CompileDefinitions ${DependencyDefinitions})
        list(APPEND CompileDefinitions ${ReflectionStaticDefinitions})
        list(REMOVE_DUPLICATES IncludeDirs)
        list(REMOVE_DUPLICATES CompileDefinitions)

        set(Arguments --module "${ModuleName}" --output "${Output}")
        get_property(GeneratedDirectory GLOBAL PROPERTY "${ModuleTarget}_GENERATED_DIR")
        if(NOT GeneratedDirectory)
            message(FATAL_ERROR "[Telos] Missing generated-header directory for ${ModuleTarget}.")
        endif()
        list(APPEND Arguments --generated-dir "${GeneratedDirectory}" --include-dir "${GeneratedDirectory}")
        # Developer source builds can provide their matching Clang resource
        # directory. Prebuilt HeaderTool parsing disables RTM SIMD intrinsics,
        # so the checked-in tool does not need a bundled resource-header tree.
        get_property(ClangResourceDir GLOBAL PROPERTY TELOS_CLANG_RESOURCE_DIR)
        if(ClangResourceDir)
            if(NOT IS_DIRECTORY "${ClangResourceDir}")
                message(FATAL_ERROR
                    "[Telos] Clang resource directory does not exist: ${ClangResourceDir}")
            endif()
            if(NOT IS_DIRECTORY "${ClangResourceDir}/include")
                message(FATAL_ERROR
                    "[Telos] Clang resource directory has no builtin include directory: ${ClangResourceDir}/include")
            endif()
            list(APPEND Arguments
                --clang-arg "-resource-dir=${ClangResourceDir}"
                --clang-arg -isystem
                --clang-arg "${ClangResourceDir}/include"
            )
        endif()
        if(CMAKE_CXX_COMPILER_TARGET)
            list(APPEND Arguments --clang-arg "--target=${CMAKE_CXX_COMPILER_TARGET}")
        endif()
        if(CMAKE_SYSROOT)
            list(APPEND Arguments --clang-arg "--sysroot=${CMAKE_SYSROOT}")
        endif()
        if(MSVC)
            list(APPEND Arguments
                --clang-arg -fms-compatibility
                --clang-arg -fms-extensions
                --clang-arg -fdelayed-template-parsing
            )
        endif()
        foreach(Header IN LISTS Headers)
            list(APPEND Arguments --header "${Header}")
        endforeach()
        foreach(IncludeDir IN LISTS IncludeDirs)
            # Some include roots (notably generated API directories) may be created
            # later in the build, so do not require them to exist at configure time.
            set(EvaluatedInclude "$<TARGET_GENEX_EVAL:${ModuleTarget},${IncludeDir}>")
            list(APPEND Arguments "--include-dir=${EvaluatedInclude}")
        endforeach()
        # These are the host compiler's implicit system headers (including the
        # C++ standard library). Pass them as system paths, not -I paths: putting
        # GCC's intrinsic headers ahead of Clang's resource headers makes Clang
        # parse GCC-only builtins such as __builtin_ia32_cmpgtps.
        foreach(SystemIncludeDir IN LISTS CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES)
            list(APPEND Arguments --system-include-dir "${SystemIncludeDir}")
        endforeach()
        foreach(Definition IN LISTS CompileDefinitions)
            set(EvaluatedDefinition
                "$<TARGET_GENEX_EVAL:${ModuleTarget},${Definition}>")
            list(APPEND Arguments "--define=${EvaluatedDefinition}")
        endforeach()

        # A stamp is the primary output so a successful no-content-change pass
        # is still recorded as complete. The generated C++ and sidecars are
        # byproducts consumed by the module's normal compilation.
        set(Stamp "${Output}.stamp")
        set(DependencyFile "${Output}.d")
        list(APPEND Arguments
            --dependency-file "${DependencyFile}"
            --dependency-target "${Stamp}")
        set(SidecarByproducts "")
        foreach(Header IN LISTS Headers)
            get_filename_component(HeaderFilename "${Header}" NAME)
            string(REGEX REPLACE "\\.[^.]*$" ".generated.h" SidecarFilename "${HeaderFilename}")
            file(READ "${Header}" HeaderContent)
            string(FIND "${HeaderContent}" "${SidecarFilename}" SidecarPosition)
            if(NOT SidecarPosition EQUAL -1)
                list(APPEND SidecarByproducts "${GeneratedDirectory}/${SidecarFilename}")
            endif()
        endforeach()
        list(REMOVE_DUPLICATES SidecarByproducts)

        # Configure-time compiler probes (for example IDE compiler-info
        # discovery) preprocess the module's precompiled core header before
        # the first build has run reflection generation. Seed missing sidecars
        # with the same bootstrap macro HeaderTool uses while parsing so those
        # probes can resolve the generated include. Existing sidecars are left
        # alone so a reconfigure never replaces real generated definitions;
        # the reflection pre-build publishes the final sidecars before any
        # module source is compiled.
        if(CMAKE_CONFIGURATION_TYPES)
            foreach(Configuration IN LISTS CMAKE_CONFIGURATION_TYPES)
                foreach(Sidecar IN LISTS SidecarByproducts)
                    _telos_seed_reflection_sidecar("${Sidecar}" "${Configuration}")
                endforeach()
            endforeach()
        else()
            foreach(Sidecar IN LISTS SidecarByproducts)
                _telos_seed_reflection_sidecar("${Sidecar}" "${CMAKE_BUILD_TYPE}")
            endforeach()
        endif()

        # The build-tool executable and module-owned headers are real build
        # dependencies. The depfile additionally records every transitively
        # included header Clang opened, so a change to a shared engine header
        # reruns reflection even when no explicit module header changed.
        # CMake 3.21+ supports DEPFILE for Ninja, Makefiles, Visual Studio,
        # and Xcode generators. Keep transitive include tracking generator-
        # independent so shared-header edits always retrigger reflection.
        add_custom_command(
            OUTPUT "${Stamp}"
            BYPRODUCTS "${Output}" ${SidecarByproducts}
            COMMAND "${ReflectionToolCommand}" ${Arguments}
            COMMAND "${CMAKE_COMMAND}" -E touch "${Stamp}"
            DEPENDS ${ReflectionToolDependencies} ${Headers}
            DEPFILE "${DependencyFile}"
            COMMENT "Generating reflected registrations for ${ModuleName}..."
            COMMAND_EXPAND_LISTS
            VERBATIM
        )
        set_property(GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_STAMP" "${Stamp}")
        set_property(GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_TARGET" "${ModuleTarget}_Reflection")
        add_custom_target("${ModuleTarget}_Reflection" DEPENDS "${Stamp}")
        get_target_property(ModuleFolder "${ModuleTarget}" FOLDER)
        set_target_properties("${ModuleTarget}_Reflection" PROPERTIES
            FOLDER "${ModuleFolder}"
            EXCLUDE_FROM_ALL TRUE)
        telos_register_build_stage_target("${ReflectionBuildStage}" "${ReflectionBuildTool}" "${ModuleTarget}_Reflection" "${ModuleTarget}")
    endforeach()

    # Preserve an explicit workspace entry point for CI and developers.
    # This is an aggregate target only: it has no commands of its own, and its
    # per-module dependencies remain output/stamp based and incremental.
    add_custom_target(TelosReflection)
    set_target_properties(TelosReflection PROPERTIES FOLDER "BuildTools" EXCLUDE_FROM_ALL TRUE)
    foreach(ModuleTarget IN LISTS Modules)
        get_property(ReflectionTarget GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_TARGET")
        if(ReflectionTarget)
            add_dependencies(TelosReflection "${ReflectionTarget}")
        endif()
    endforeach()

    # Reflection for a module must wait for dependency sidecars and rerun when
    # those dependency reflection outputs are regenerated.
    foreach(ModuleTarget IN LISTS Modules)
        get_property(ReflectionTarget GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_TARGET")
        get_property(Stamp GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_STAMP")
        get_property(Dependencies GLOBAL PROPERTY "${ModuleTarget}_DEPS")
        get_property(PublicInterfaceDependencies GLOBAL PROPERTY "${ModuleTarget}_PUBLIC_INTERFACE_DEPS")
        get_property(PrivateInterfaceDependencies GLOBAL PROPERTY "${ModuleTarget}_PRIVATE_INTERFACE_DEPS")
        foreach(Dependency IN LISTS Dependencies PublicInterfaceDependencies PrivateInterfaceDependencies)
            if(NOT Dependency)
                continue()
            endif()
            string(REPLACE "::" "_" DependencyTarget "Module_${Dependency}")
            get_property(DependencyStamp GLOBAL PROPERTY "${DependencyTarget}_REFLECTION_STAMP")
            get_property(DependencyReflectionTarget GLOBAL PROPERTY "${DependencyTarget}_REFLECTION_TARGET")
            if(DependencyStamp AND DependencyReflectionTarget)
                add_custom_command(OUTPUT "${Stamp}" APPEND DEPENDS "${DependencyStamp}")
                add_dependencies("${ReflectionTarget}" "${DependencyReflectionTarget}")
            endif()
        endforeach()
    endforeach()
endfunction()

function(telos_finalize_build_tool_dependencies)
    get_property(BUILD_TOOL_PROJECTS GLOBAL PROPERTY TELOS_BUILD_TOOL_PROJECTS)
    foreach(BUILD_TOOL_NAME IN LISTS BUILD_TOOL_PROJECTS)
        if(NOT TARGET "${BUILD_TOOL_NAME}")
            continue()
        endif()

        get_property(DEPENDENCY_MODULES GLOBAL PROPERTY
            "TELOS_BUILD_TOOL_${BUILD_TOOL_NAME}_DEPENDENCY_MODULES")
        if(NOT DEPENDENCY_MODULES)
            continue()
        endif()

        set_property(GLOBAL PROPERTY TELOS_VISITED "")
        set_property(GLOBAL PROPERTY TELOS_VISITING "")
        set_property(GLOBAL PROPERTY TELOS_CLOSURE_TARGETS "")
        foreach(DEPENDENCY_MODULE IN LISTS DEPENDENCY_MODULES)
            string(REPLACE "::" "_" DEPENDENCY_TARGET "Module_${DEPENDENCY_MODULE}")
            if(NOT TARGET "${DEPENDENCY_TARGET}")
                message(FATAL_ERROR
                    "[Telos] Build tool '${BUILD_TOOL_NAME}' depends on unknown module '${DEPENDENCY_MODULE}'.")
            endif()
            telos_visit_module("${DEPENDENCY_TARGET}")
        endforeach()
        get_property(DEPENDENCY_CLOSURE GLOBAL PROPERTY TELOS_CLOSURE_TARGETS)
        if(NOT DEPENDENCY_CLOSURE)
            message(FATAL_ERROR
                "[Telos] Build tool '${BUILD_TOOL_NAME}' has module dependencies but no runtime dependency closure.")
        endif()

        # Stage the complete native module closure beside the tool, never in a game package.
        telos_create_staging_target(
            "${BUILD_TOOL_NAME}" "${DEPENDENCY_CLOSURE}"
            "$<TARGET_FILE_DIR:${BUILD_TOOL_NAME}>")
    endforeach()
endfunction()

function(telos_orchestrate_workspace)
    set(TEMPLATE_DIR "${CMAKE_SOURCE_DIR}/Templates")
    set(BUILD_TOOLS_DIR "${CMAKE_SOURCE_DIR}/BuildTools")
    option(TELOS_ENGINE_DEVELOPER
        "Enable engine-developer projects and build developer-only build tools from source" OFF)
    option(TELOS_BUILD_TOOLS_ONLY
        "Configure only developer build tools; skip runtime projects and third-party engine dependencies" OFF)
    # Discover projects through their descriptors, not every top-level
    # directory. Generated output roots (for example Build/) must not change
    # the workspace project-discovery glob after the first build.
    file(GLOB ROOT_PROJECT_DESCRIPTORS
        RELATIVE "${CMAKE_SOURCE_DIR}"
        CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/*/Target.cmake")
    set(DISCOVERED_PROJECTS "")
    set(BUILD_TOOL_PROJECTS "")
    set(DEVELOPER_PROJECTS "")
    set(RUNTIME_PROJECTS "")
    set_property(GLOBAL PROPERTY TELOS_DECLARED_BUILD_STAGES "")

    # All projects use the same descriptor discovery. A build tool is a
    # project role with an assigned stage, not a separate project-discovery path.
    foreach(PROJECT_DESCRIPTOR IN LISTS ROOT_PROJECT_DESCRIPTORS)
        get_filename_component(ITEM_DIR "${CMAKE_SOURCE_DIR}/${PROJECT_DESCRIPTOR}" DIRECTORY)
        get_filename_component(ITEM "${ITEM_DIR}" NAME)
        list(APPEND DISCOVERED_PROJECTS "${ITEM}")

        telos_load_project_descriptor("${ITEM_DIR}")

        if(PROJECT_KIND STREQUAL "BUILD_TOOL")
            # Role, output type, stage syntax, and capability syntax were
            # validated by the shared project descriptor loader.
            get_property(DECLARING_PROJECT GLOBAL PROPERTY "TELOS_BUILD_TOOL_${ITEM}_PROJECT")
            if(DECLARING_PROJECT)
                message(FATAL_ERROR "[Telos] Build tool '${ITEM}' is declared more than once.")
            endif()
            set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${ITEM}_PROJECT" "${ITEM}")
            set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${ITEM}_STAGE" "${BUILD_STAGE}")
            if(BUILD_TOOL_CAPABILITY)
                get_property(CAPABILITY_PROVIDER GLOBAL PROPERTY
                    "TELOS_BUILD_TOOL_CAPABILITY_${BUILD_TOOL_CAPABILITY}_PROJECT")
                if(CAPABILITY_PROVIDER)
                    message(FATAL_ERROR
                        "[Telos] Build-tool capability '${BUILD_TOOL_CAPABILITY}' is provided by both "
                        "'${CAPABILITY_PROVIDER}' and '${ITEM}'.")
                endif()
                set_property(GLOBAL PROPERTY
                    "TELOS_BUILD_TOOL_CAPABILITY_${BUILD_TOOL_CAPABILITY}_PROJECT" "${ITEM}")
            endif()
            set_property(GLOBAL APPEND PROPERTY TELOS_DECLARED_BUILD_STAGES "${BUILD_STAGE}")
            list(APPEND BUILD_TOOL_PROJECTS "${ITEM}")

            if(NOT TELOS_ENGINE_DEVELOPER)
                set(TOOL_DISTRIBUTION "")
                foreach(CANDIDATE
                        "${BUILD_TOOLS_DIR}/${CMAKE_HOST_SYSTEM_NAME}-${CMAKE_HOST_SYSTEM_PROCESSOR}/${ITEM}${CMAKE_EXECUTABLE_SUFFIX}"
                        "${BUILD_TOOLS_DIR}/${ITEM}${CMAKE_EXECUTABLE_SUFFIX}")
                    if(EXISTS "${CANDIDATE}")
                        set(TOOL_DISTRIBUTION "${CANDIDATE}")
                        break()
                    endif()
                endforeach()
                if(NOT TOOL_DISTRIBUTION)
                    if(BUILD_TOOL_OPTIONAL)
                        set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${ITEM}_PREBUILT_UNAVAILABLE" ON)
                        message(STATUS
                            "[Telos] Optional build tool '${ITEM}' has no prebuilt distribution; "
                            "projects using its capability must enable TELOS_ENGINE_DEVELOPER or install the tool.")
                    else()
                        message(FATAL_ERROR
                            "[Telos] Required build tool '${ITEM}' is missing for ${CMAKE_HOST_SYSTEM_NAME}-${CMAKE_HOST_SYSTEM_PROCESSOR}. "
                            "Expected ${BUILD_TOOLS_DIR}/${CMAKE_HOST_SYSTEM_NAME}-${CMAKE_HOST_SYSTEM_PROCESSOR}/${ITEM}${CMAKE_EXECUTABLE_SUFFIX}. "
                            "This is an incomplete engine distribution; normal users must not need LLVM/Clang development files.")
                    endif()
                else()
                    set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${ITEM}_PREBUILT_PATH" "${TOOL_DISTRIBUTION}")
                    message(STATUS "[Telos] Using build tool '${ITEM}': ${TOOL_DISTRIBUTION}")
                endif()
            else()
                message(STATUS "[Telos] Building developer-only build tool '${ITEM}' from source (stage ${BUILD_STAGE}).")
            endif()
        endif()

        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_KIND" "${PROJECT_KIND}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_SHADER_BACKENDS" "${SHADER_BACKENDS}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_BUILD_STAGE" "${BUILD_STAGE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_DEVELOPER_ONLY" "${DEVELOPER_ONLY}")
        set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${ITEM}_DEPENDENCY_MODULES" "${BUILD_TOOL_DEPENDENCY_MODULES}")
        set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${ITEM}_OPTIONAL" "${BUILD_TOOL_OPTIONAL}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_TARGET_TYPE" "${TARGET_TYPE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_ENTRY_POINT" "${ENTRY_POINT_MODULE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_BAKED_IN_MODULES" "${BAKED_IN_MODULES}")

        if(DEVELOPER_ONLY AND NOT TELOS_ENGINE_DEVELOPER)
            continue()
        endif()

        configure_file("${TEMPLATE_DIR}/ProjectTemplate.cmake" "${ITEM_DIR}/CMakeLists.txt" COPYONLY)
        if(PROJECT_KIND STREQUAL "RUNTIME")
            # Configuration templates are conventions, not project-specific
            # CMake behavior. Copy every available template into each runtime
            # project's Config directory, preserving project-owned edits.
            file(GLOB CONFIG_TEMPLATES CONFIGURE_DEPENDS
                "${TEMPLATE_DIR}/Config/*.ini")
            if(CONFIG_TEMPLATES)
                set(PROJECT_CONFIG_DIR "${ITEM_DIR}/Config")
                file(MAKE_DIRECTORY "${PROJECT_CONFIG_DIR}")
                foreach(CONFIG_TEMPLATE IN LISTS CONFIG_TEMPLATES)
                    get_filename_component(CONFIG_FILENAME "${CONFIG_TEMPLATE}" NAME)
                    if(NOT EXISTS "${PROJECT_CONFIG_DIR}/${CONFIG_FILENAME}")
                        configure_file(
                            "${CONFIG_TEMPLATE}"
                            "${PROJECT_CONFIG_DIR}/${CONFIG_FILENAME}"
                            COPYONLY
                        )
                    endif()
                endforeach()
            endif()
        endif()
    endforeach()

    list(REMOVE_DUPLICATES BUILD_TOOL_PROJECTS)
    get_property(DECLARED_BUILD_STAGES GLOBAL PROPERTY TELOS_DECLARED_BUILD_STAGES)
    list(REMOVE_DUPLICATES DECLARED_BUILD_STAGES)
    set_property(GLOBAL PROPERTY TELOS_DECLARED_BUILD_STAGES "${DECLARED_BUILD_STAGES}")
    set_property(GLOBAL PROPERTY TELOS_BUILD_TOOL_PROJECTS "${BUILD_TOOL_PROJECTS}")
    set_property(GLOBAL PROPERTY TELOS_DISCOVERED_PROJECTS "${DISCOVERED_PROJECTS}")

    if(TELOS_BUILD_TOOLS_ONLY)
        if(NOT BUILD_TOOL_PROJECTS)
            message(FATAL_ERROR "[Telos] No build-tool projects were discovered.")
        endif()
        if(TELOS_ENGINE_DEVELOPER)
            foreach(PROJ IN LISTS BUILD_TOOL_PROJECTS)
                get_property(TOOL_DEPENDENCIES GLOBAL PROPERTY "TELOS_BUILD_TOOL_${PROJ}_DEPENDENCY_MODULES")
                if(TOOL_DEPENDENCIES)
                    message(STATUS
                        "[Telos] Skipping '${PROJ}' in TELOS_BUILD_TOOLS_ONLY because it links runtime engine modules.")
                else()
                    add_subdirectory("${PROJ}")
                endif()
            endforeach()
        endif()
        return()
    endif()

    foreach(PROJ IN LISTS DISCOVERED_PROJECTS)
        get_property(PROJECT_KIND GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_KIND")
        get_property(IS_DEVELOPER_ONLY GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_DEVELOPER_ONLY")
        if(PROJECT_KIND STREQUAL "BUILD_TOOL")
            continue()
        elseif(IS_DEVELOPER_ONLY)
            if(TELOS_ENGINE_DEVELOPER)
                list(APPEND DEVELOPER_PROJECTS "${PROJ}")
            endif()
        else()
            list(APPEND RUNTIME_PROJECTS "${PROJ}")
        endif()
    endforeach()
    # Developer-only runtime projects (for example, renderer integration
    # harnesses) may link ordinary engine modules. Configure the runtime
    # dependency graph first, then add developer projects before module-
    # dependent build tools.
    foreach(PROJ IN LISTS RUNTIME_PROJECTS)
        add_subdirectory("${PROJ}")
    endforeach()
    foreach(PROJ IN LISTS DEVELOPER_PROJECTS)
        add_subdirectory("${PROJ}")
    endforeach()
    # Runtime modules are configured before module-dependent build tools.
    # HeaderTool remains standalone; ShaderCooker links Engine::Shaders.
    if(TELOS_ENGINE_DEVELOPER)
        foreach(PROJ IN LISTS BUILD_TOOL_PROJECTS)
            add_subdirectory("${PROJ}")
        endforeach()
    endif()

    telos_generate_reflection_sources()
    foreach(PROJ IN LISTS RUNTIME_PROJECTS)
        telos_compute_project_baked_modules("${PROJ}")
    endforeach()
    telos_resolve_module_lifetime_policies()
    foreach(PROJ IN LISTS RUNTIME_PROJECTS)
        telos_package_project("${PROJ}")
        telos_generate_project_shader_cooking(
            "${PROJ}" "${CMAKE_SOURCE_DIR}/Build/Binaries/$<CONFIG>/${PROJ}")
    endforeach()
    telos_finalize_build_tool_dependencies()
    telos_finalize_build_stages()
endfunction()
