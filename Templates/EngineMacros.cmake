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

function(telos_generate_reflection_sources)
    telos_get_host_tool(HeaderTool ReflectionToolCommand ReflectionToolDependencies)

    get_property(Modules GLOBAL PROPERTY TELOS_ALL_REGISTERED_MODULES)
    set(PrebuildCommands "")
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
        list(REMOVE_DUPLICATES IncludeDirs)
        list(REMOVE_DUPLICATES CompileDefinitions)

        set(Arguments --module "${ModuleName}" --output "${Output}")
        get_property(GeneratedDirectory GLOBAL PROPERTY "${ModuleTarget}_GENERATED_DIR")
        if(NOT GeneratedDirectory)
            message(FATAL_ERROR "[Telos] Missing generated-header directory for ${ModuleTarget}.")
        endif()
        list(APPEND Arguments --generated-dir "${GeneratedDirectory}" --include-dir "${GeneratedDirectory}")
        # A source build can hand the tool its Clang resource directory. A
        # prebuilt tool locates its bundled resource directory itself, so this
        # block is optional rather than a configure-time requirement.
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

        # The pre-build executable and module-owned headers are real build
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
        add_dependencies("${ModuleTarget}" "${ModuleTarget}_Reflection")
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

function(telos_orchestrate_workspace)
    set(TEMPLATE_DIR "${CMAKE_SOURCE_DIR}/Templates")
    set(BUILD_TOOLS_DIR "${CMAKE_SOURCE_DIR}/BuildTools")
    option(TELOS_ENGINE_DEVELOPER
        "Enable engine-developer tooling and build host tools from source (requires LLVM/Clang development files)" OFF)
    option(TELOS_HOST_TOOLS_ONLY
        "Configure only developer host tools; skip runtime projects and third-party engine dependencies" OFF)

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
        set(PROJECT_KIND "RUNTIME")
        include("${ITEM_DIR}/Target.cmake")
        set(HOST_TOOL_TARGET "")
        if(PROJECT_KIND STREQUAL "HOST_TOOL")
            # The project folder is the host executable identity.
            set(HOST_TOOL_TARGET "${ITEM}")
        elseif(NOT PROJECT_KIND STREQUAL "RUNTIME")
            message(FATAL_ERROR "[Telos] Project ${ITEM} has unsupported PROJECT_KIND ${PROJECT_KIND}.")
        endif()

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

    # A host-tools-only configure is used to build or test host tooling itself.
    # It deliberately stops before any runtime project is added, so engine
    # dependencies (SDL, RmlUi, bgfx, etc.) are neither fetched nor configured.
    # Developer mode builds the tool from source; ordinary mode resolves the
    # checked-in distribution for fixture tests.
    if(TELOS_HOST_TOOLS_ONLY)
        if(NOT HOST_TOOL_PROJECTS)
            message(FATAL_ERROR "[Telos] No host-tool projects were discovered.")
        endif()
        if(TELOS_ENGINE_DEVELOPER)
            foreach(PROJ IN LISTS HOST_TOOL_PROJECTS)
                add_subdirectory("${PROJ}")
            endforeach()
        endif()
        return()
    endif()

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
