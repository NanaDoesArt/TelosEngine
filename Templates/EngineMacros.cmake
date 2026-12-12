include("${CMAKE_CURRENT_LIST_DIR}/BootGraph.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Packaging.cmake")

# Resolves the executable supplied by the workspace pre-build stage.
# A source build returns a generator expression plus its target dependency;
# a prebuilt distribution returns the executable path as a file dependency.
function(telos_prebuild_tool OUT_COMMAND OUT_DEPENDENCIES)
    get_property(PrebuildTarget GLOBAL PROPERTY TELOS_PREBUILD_EXECUTABLE_TARGET)
    get_property(PrebuildPath GLOBAL PROPERTY TELOS_PREBUILD_EXECUTABLE_PATH)
    if(PrebuildTarget AND TARGET "${PrebuildTarget}")
        set(${OUT_COMMAND} "$<TARGET_FILE:${PrebuildTarget}>" PARENT_SCOPE)
        set(${OUT_DEPENDENCIES} "${PrebuildTarget}" PARENT_SCOPE)
    elseif(PrebuildPath)
        set(${OUT_COMMAND} "${PrebuildPath}" PARENT_SCOPE)
        set(${OUT_DEPENDENCIES} "${PrebuildPath}" PARENT_SCOPE)
    else()
        message(FATAL_ERROR
            "[Telos] No pre-build tool is available. Mark a project with "
            "PREBUILD_STEP ON in its Target.cmake, or provide the prebuilt "
            "executable named by PreBuild.cmake.")
    endif()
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
    telos_prebuild_tool(ReflectionToolCommand ReflectionToolDependencies)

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
        set_target_properties("${ModuleTarget}_Reflection" PROPERTIES FOLDER "Modules" EXCLUDE_FROM_ALL TRUE)
        add_dependencies("${ModuleTarget}" "${ModuleTarget}_Reflection")
    endforeach()

    # Preserve an explicit workspace entry point for CI and developers.
    # This is an aggregate target only: it has no commands of its own, and its
    # per-module dependencies remain output/stamp based and incremental.
    add_custom_target(TelosReflectionPrebuild)
    set_target_properties(TelosReflectionPrebuild PROPERTIES FOLDER "BuildTools" EXCLUDE_FROM_ALL TRUE)
    foreach(ModuleTarget IN LISTS Modules)
        get_property(ReflectionTarget GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_TARGET")
        if(ReflectionTarget)
            add_dependencies(TelosReflectionPrebuild "${ReflectionTarget}")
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

    # The optional workspace descriptor names the pre-build project and where a
    # prebuilt copy of its executable may live. Without a descriptor the single
    # project that declares PREBUILD_STEP is selected.
    set(TELOS_PREBUILD_PROJECT "")
    set(TELOS_PREBUILD_EXECUTABLE "")
    set(TELOS_PREBUILD_PREBUILT_DIR "${CMAKE_SOURCE_DIR}/BuildTools")
    option(TELOS_ENGINE_DEVELOPER
        "Enable engine-developer tooling and build host tools from source (requires LLVM/Clang development files)" OFF)
    option(TELOS_PREBUILD_FROM_SOURCE
        "ENGINE MAINTAINERS ONLY: configure and build the host pre-build tool from source (requires LLVM/Clang development files)" OFF)
    option(TELOS_HEADER_TOOL_ONLY
        "Configure only the source-built HeaderTool and its standalone tests" OFF)

    # Engine-developer mode is the supported, discoverable entry point for
    # maintainers. It opts into the source-built toolchain and exposes one
    # aggregate target rather than requiring developers to know internal
    # pre-build project target names.
    if(TELOS_ENGINE_DEVELOPER)
        set(TELOS_PREBUILD_FROM_SOURCE ON)
        # This entry point configures the host-tool workspace only. Developers
        # can configure the regular engine workspace separately for runtime
        # compilation; this keeps tool setup independent of SDL/bgfx/etc.
        set(TELOS_HEADER_TOOL_ONLY ON)
    endif()
    if(EXISTS "${CMAKE_SOURCE_DIR}/PreBuild.cmake")
        include("${CMAKE_SOURCE_DIR}/PreBuild.cmake")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${CMAKE_SOURCE_DIR}/PreBuild.cmake")
    endif()

    file(GLOB ROOT_ITEMS RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/*")
    set(DISCOVERED_PROJECTS "")
    set(PREBUILD_PROJECTS "")

    # 1. Discover explicitly declared projects (folders containing Target.cmake)
    foreach(ITEM ${ROOT_ITEMS})
        set(ITEM_DIR "${CMAKE_SOURCE_DIR}/${ITEM}")
        if(NOT IS_DIRECTORY "${ITEM_DIR}" OR NOT EXISTS "${ITEM_DIR}/Target.cmake")
            continue()
        endif()

        list(APPEND DISCOVERED_PROJECTS "${ITEM}")

        # The selected host tool is part of the source repository, but normal
        # engine users consume its checked-in executable. Do not even include
        # its Target.cmake descriptor or generate/configure its project unless
        # a maintainer explicitly opts into a source build.
        if(ITEM STREQUAL TELOS_PREBUILD_PROJECT AND NOT TELOS_PREBUILD_FROM_SOURCE)
            if(NOT TELOS_PREBUILD_EXECUTABLE)
                set(TELOS_PREBUILD_EXECUTABLE "${ITEM}")
            endif()
            set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_TARGET_TYPE" "UTILITY")
            set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_ENTRY_POINT" "")
            set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_BAKED_IN_MODULES" "")
            set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_PREBUILD" ON)
            set_property(GLOBAL PROPERTY
                "TELOS_PROJECT_${ITEM}_PREBUILD_EXECUTABLE" "${TELOS_PREBUILD_EXECUTABLE}")
            list(APPEND PREBUILD_PROJECTS "${ITEM}")
            message(STATUS
                "[Telos] HeaderTool source project is excluded; a checked-in host executable is required.")
            continue()
        endif()

        set(TARGET_TYPE "LIBRARY")
        set(ENTRY_POINT_MODULE "")
        set(BAKED_IN_MODULES "")
        set(PREBUILD_STEP OFF)
        set(PREBUILD_EXECUTABLE "")
        include("${ITEM_DIR}/Target.cmake")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_TARGET_TYPE" "${TARGET_TYPE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_ENTRY_POINT" "${ENTRY_POINT_MODULE}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_BAKED_IN_MODULES" "${BAKED_IN_MODULES}")
        set_property(GLOBAL PROPERTY "TELOS_PROJECT_${ITEM}_PREBUILD" "${PREBUILD_STEP}")
        if(PREBUILD_STEP)
            if(NOT PREBUILD_EXECUTABLE)
                set(PREBUILD_EXECUTABLE "${ITEM}")
            endif()
            list(APPEND PREBUILD_PROJECTS "${ITEM}")
            set_property(GLOBAL PROPERTY
                "TELOS_PROJECT_${ITEM}_PREBUILD_EXECUTABLE" "${PREBUILD_EXECUTABLE}")
        endif()

        # Generate project build files. A pre-build project has no runtime
        # configuration, so only runtime projects receive seeded settings.
        configure_file("${TEMPLATE_DIR}/ProjectTemplate.cmake" "${ITEM_DIR}/CMakeLists.txt" COPYONLY)

        if(NOT PREBUILD_STEP)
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
        endif()
    endforeach()

    set_property(GLOBAL PROPERTY TELOS_DISCOVERED_PROJECTS "${DISCOVERED_PROJECTS}")

    # 2. Select the pre-build project and decide how to obtain its executable.
    set(PREBUILD_FROM_SOURCE OFF)
    if(NOT TELOS_PREBUILD_PROJECT AND PREBUILD_PROJECTS)
        list(LENGTH PREBUILD_PROJECTS PREBUILD_PROJECT_COUNT)
        if(PREBUILD_PROJECT_COUNT EQUAL 1)
            list(GET PREBUILD_PROJECTS 0 TELOS_PREBUILD_PROJECT)
        else()
            message(FATAL_ERROR
                "[Telos] Multiple projects set PREBUILD_STEP. Name the one to use "
                "in PreBuild.cmake with TELOS_PREBUILD_PROJECT.")
        endif()
    endif()

    if(TELOS_PREBUILD_PROJECT)
        if(NOT TELOS_PREBUILD_PROJECT IN_LIST DISCOVERED_PROJECTS)
            message(FATAL_ERROR
                "[Telos] PreBuild.cmake names unknown project '${TELOS_PREBUILD_PROJECT}'.")
        endif()

        get_property(IS_PREBUILD GLOBAL PROPERTY
            "TELOS_PROJECT_${TELOS_PREBUILD_PROJECT}_PREBUILD")
        if(NOT IS_PREBUILD)
            message(FATAL_ERROR
                "[Telos] Pre-build project '${TELOS_PREBUILD_PROJECT}' must set "
                "PREBUILD_STEP ON in its Target.cmake.")
        endif()

        if(NOT TELOS_PREBUILD_EXECUTABLE)
            get_property(TELOS_PREBUILD_EXECUTABLE GLOBAL PROPERTY
                "TELOS_PROJECT_${TELOS_PREBUILD_PROJECT}_PREBUILD_EXECUTABLE")
        endif()

        # Prefer a platform-specific subdirectory so one tree can carry binaries
        # for more than one target, then fall back to the flat layout.
        set(PREBUILT_EXECUTABLE "")
        foreach(PREBUILT_CANDIDATE
                "${TELOS_PREBUILD_PREBUILT_DIR}/${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}/${TELOS_PREBUILD_EXECUTABLE}${CMAKE_EXECUTABLE_SUFFIX}"
                "${TELOS_PREBUILD_PREBUILT_DIR}/${TELOS_PREBUILD_EXECUTABLE}${CMAKE_EXECUTABLE_SUFFIX}")
            if(EXISTS "${PREBUILT_CANDIDATE}")
                set(PREBUILT_EXECUTABLE "${PREBUILT_CANDIDATE}")
                break()
            endif()
        endforeach()

        if(TELOS_PREBUILD_FROM_SOURCE)
            set(PREBUILD_FROM_SOURCE ON)
            message(STATUS
                "[Telos] Building pre-build project '${TELOS_PREBUILD_PROJECT}' from source (maintainer opt-in).")
        elseif(PREBUILT_EXECUTABLE)
            set_property(GLOBAL PROPERTY TELOS_PREBUILD_EXECUTABLE_PATH
                "${PREBUILT_EXECUTABLE}")
            message(STATUS
                "[Telos] Using checked-in ${TELOS_PREBUILD_EXECUTABLE}: ${PREBUILT_EXECUTABLE}")
        else()
            message(FATAL_ERROR
                "[Telos] The checked-in HeaderTool is missing for ${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}. "
                "This is an engine distribution error. Engine users should not build HeaderTool or install LLVM. "
                "Engine maintainers can opt into a source build with -DTELOS_PREBUILD_FROM_SOURCE=ON.")
        endif()
    elseif(TELOS_PREBUILD_FROM_SOURCE)
        message(FATAL_ERROR
            "[Telos] TELOS_PREBUILD_FROM_SOURCE is ON but no project sets "
            "PREBUILD_STEP in its Target.cmake.")
    endif()

    # 3. Configure the pre-build project first when building from source, then
    #    every runtime project. A prebuilt executable replaces the project
    #    entirely, so its toolchain is never discovered.
    if(PREBUILD_FROM_SOURCE AND TELOS_PREBUILD_PROJECT)
        add_subdirectory("${TELOS_PREBUILD_PROJECT}")
    endif()

    if(TELOS_ENGINE_DEVELOPER)
        if(NOT TARGET TelosReflectionHeaderTool)
            message(FATAL_ERROR
                "[Telos] Engine-developer mode requires the HeaderTool source project "
                "to define TelosReflectionHeaderTool.")
        endif()
        add_custom_target(TelosEngineDeveloper
            COMMENT "[Telos] Building engine-developer host tools")
        add_dependencies(TelosEngineDeveloper TelosReflectionHeaderTool)
        set_target_properties(TelosEngineDeveloper PROPERTIES FOLDER "BuildTools")
        message(STATUS
            "[Telos] Engine-developer tooling enabled. Build it with --target TelosEngineDeveloper.")
    endif()

    # HeaderTool distribution builds are host-tool builds, not engine builds.
    # Avoid configuring runtime projects and their third-party dependencies
    # (SDL, RmlUi, etc.) when CI only needs to compile/package the host tool.
    if(TELOS_HEADER_TOOL_ONLY)
        if(NOT TELOS_PREBUILD_PROJECT)
            message(FATAL_ERROR
                "[Telos] TELOS_HEADER_TOOL_ONLY requires a configured pre-build project.")
        endif()
        message(STATUS
            "[Telos] HeaderTool-only configuration: runtime projects and engine dependencies are excluded.")
        return()
    endif()

    set(RUNTIME_PROJECTS "")
    foreach(PROJ ${DISCOVERED_PROJECTS})
        get_property(IS_PREBUILD GLOBAL PROPERTY "TELOS_PROJECT_${PROJ}_PREBUILD")
        if(NOT IS_PREBUILD)
            list(APPEND RUNTIME_PROJECTS "${PROJ}")
        endif()
    endforeach()
    foreach(PROJ ${RUNTIME_PROJECTS})
        add_subdirectory("${PROJ}")
    endforeach()

    # All module targets now exist, so reflection parsing sees complete dependency usage.
    telos_generate_reflection_sources()


    # Resolve each executable's baked set first so its members and their native
    # dependencies receive the correct process-resident lifetime policy.
    foreach(PROJ ${RUNTIME_PROJECTS})
        telos_compute_project_baked_modules("${PROJ}")
    endforeach()

    # Resolve native image lifetime constraints after every module has registered metadata.
    telos_resolve_module_lifetime_policies()

    # 4. Assemble Executable & Library packaging targets. Pre-build projects are
    #    host tools and are intentionally not packaged.
    foreach(PROJ ${RUNTIME_PROJECTS})
        telos_package_project("${PROJ}")
    endforeach()
endfunction()
