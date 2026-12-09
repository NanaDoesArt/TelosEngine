include("${CMAKE_CURRENT_LIST_DIR}/BootGraph.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Packaging.cmake")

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
                if(Value MATCHES "^\\$<BUILD_INTERFACE:(.*)>$")
                    list(APPEND Includes "${CMAKE_MATCH_1}")
                elseif(NOT Value MATCHES "\\$<")
                    list(APPEND Includes "${Value}")
                endif()
            endforeach()
        endif()
    endforeach()
    get_target_property(TargetDefinitions "${TargetName}" INTERFACE_COMPILE_DEFINITIONS)
    if(TargetDefinitions AND NOT TargetDefinitions STREQUAL "TargetDefinitions-NOTFOUND")
        foreach(Value IN LISTS TargetDefinitions)
            if(NOT Value MATCHES "\\$<")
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
    get_property(ReflectionToolTarget GLOBAL PROPERTY TELOS_REFLECTION_HEADER_TOOL_TARGET)
    if(NOT ReflectionToolTarget OR NOT TARGET "${ReflectionToolTarget}")
        message(FATAL_ERROR
            "[Telos] The Engine reflection header tool was not configured. "
            "Expected the HeaderTool project to define TelosReflectionHeaderTool.")
    endif()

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
        get_property(ClangResourceDir GLOBAL PROPERTY TELOS_CLANG_RESOURCE_DIR)
        if(NOT ClangResourceDir OR NOT IS_DIRECTORY "${ClangResourceDir}")
            message(FATAL_ERROR
                "[Telos] HeaderTool did not provide a valid Clang resource directory.")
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
            if(NOT IncludeDir MATCHES "\\$<")
                list(APPEND Arguments --include-dir "${IncludeDir}")
            endif()
        endforeach()
        # These are the host compiler's implicit system headers (including the
        # C++ standard library). Pass them as system paths, not -I paths: putting
        # GCC's intrinsic headers ahead of Clang's resource headers makes Clang
        # parse GCC-only builtins such as __builtin_ia32_cmpgtps.
        foreach(SystemIncludeDir IN LISTS CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES)
            list(APPEND Arguments --system-include-dir "${SystemIncludeDir}")
        endforeach()
        foreach(Definition IN LISTS CompileDefinitions)
            list(APPEND Arguments --define "${Definition}")
        endforeach()

        set(ScriptContent "execute_process(COMMAND \"$<TARGET_FILE:${ReflectionToolTarget}>\"")
        foreach(Argument IN LISTS Arguments)
            string(REPLACE "\\" "\\\\" EscapedArgument "${Argument}")
            string(REPLACE "\"" "\\\"" EscapedArgument "${EscapedArgument}")
            string(APPEND ScriptContent " \"${EscapedArgument}\"")
        endforeach()
        string(APPEND ScriptContent
            "\n    RESULT_VARIABLE ToolResult)\n"
            "if(NOT ToolResult EQUAL 0)\n"
            "    message(FATAL_ERROR \"Clang reflection parsing failed for ${ModuleName}.\")\n"
            "endif()\n"
        )
        get_property(ScriptPath GLOBAL PROPERTY "${ModuleTarget}_REFLECTION_SCRIPT")
        file(GENERATE OUTPUT "${ScriptPath}" CONTENT "${ScriptContent}")
        if(PrebuildCommands)
            list(APPEND PrebuildCommands COMMAND)
        endif()
        list(APPEND PrebuildCommands "${CMAKE_COMMAND}" -P "${ScriptPath}")
    endforeach()

    # Always run generation before compilation, while keeping the host executable
    # incremental and outside the default build unless this step requires it.
    add_custom_target(TelosReflectionPrebuild
        ${PrebuildCommands}
        COMMENT "Generating reflected registrations for Engine modules..."
        VERBATIM)
    add_dependencies(TelosReflectionPrebuild "${ReflectionToolTarget}")

    foreach(ModuleTarget IN LISTS Modules)
        add_dependencies("${ModuleTarget}" TelosReflectionPrebuild)
    endforeach()
endfunction()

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

    # All module targets now exist, so reflection parsing sees complete dependency usage.
    telos_generate_reflection_sources()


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
