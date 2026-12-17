# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "Default")

set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::RObject
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::Serialization
        Engine::Config
        Engine::Engine
        Tests::AllocatorProbe
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)

# Test module build dependencies and boot stage.
set(LOADING_PHASE "Default")

set(PUBLIC_DEPENDENCY_MODULES
    Engine::Core
    Engine::RObject
)

set(PRIVATE_DEPENDENCY_MODULES
    Engine::Serialization
    Engine::Config
    Engine::Engine
    Tests::AllocatorProbe
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES)
set(THIRD_PARTY_DEPENDENCIES)

# Compile-contract checks are tests, not configure prerequisites. The helper
# below snapshots the API include usage of the real workspace targets into a
# tiny standalone CMake project that CTest configures in a short temp path.
function(_telos_collect_compile_probe_includes TargetName OutIncludes OutSystemIncludes)
    set(_visited ${ARGN})
    if(TargetName IN_LIST _visited)
        set(${OutIncludes} "" PARENT_SCOPE)
        set(${OutSystemIncludes} "" PARENT_SCOPE)
        return()
    endif()
    list(APPEND _visited "${TargetName}")

    set(_includes "")
    set(_system_includes "")
    foreach(_property INTERFACE_INCLUDE_DIRECTORIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
        get_target_property(_values "${TargetName}" ${_property})
        if(NOT _values OR _values STREQUAL "_values-NOTFOUND")
            continue()
        endif()

        foreach(_value IN LISTS _values)
            set(_resolved "")
            if(_value MATCHES "^\\$<BUILD_INTERFACE:(.*)>$")
                set(_resolved "${CMAKE_MATCH_1}")
            elseif(_value MATCHES "^\\$<INSTALL_INTERFACE:(.*)>$")
                set(_install_include "${CMAKE_MATCH_1}")
                if(IS_ABSOLUTE "${_install_include}")
                    list(APPEND _resolved "${_install_include}")
                else()
                    get_property(_package_prefixes GLOBAL PROPERTY TELOS_RESOLVED_PACKAGE_PREFIXES)
                    foreach(_prefix IN LISTS _package_prefixes CMAKE_PREFIX_PATH)
                        if(IS_DIRECTORY "${_prefix}/${_install_include}")
                            list(APPEND _resolved "${_prefix}/${_install_include}")
                        endif()
                    endforeach()
                endif()
            elseif(NOT _value MATCHES "\\$<")
                set(_resolved "${_value}")
            endif()

            if(_resolved)
                list(APPEND _includes ${_resolved})
                if(_property STREQUAL "INTERFACE_SYSTEM_INCLUDE_DIRECTORIES")
                    list(APPEND _system_includes ${_resolved})
                endif()
            endif()
        endforeach()
    endforeach()

    get_target_property(_dependencies "${TargetName}" INTERFACE_LINK_LIBRARIES)
    if(_dependencies AND NOT _dependencies STREQUAL "_dependencies-NOTFOUND")
        foreach(_dependency IN LISTS _dependencies)
            if(_dependency MATCHES "^\\$<LINK_ONLY:([^<>]+)>$")
                set(_dependency_target "${CMAKE_MATCH_1}")
            else()
                string(GENEX_STRIP "${_dependency}" _dependency_target)
            endif()
            if(TARGET "${_dependency_target}")
                _telos_collect_compile_probe_includes(
                    "${_dependency_target}" _child_includes _child_system_includes ${_visited})
                list(APPEND _includes ${_child_includes})
                list(APPEND _system_includes ${_child_system_includes})
            endif()
        endforeach()
    endif()

    list(REMOVE_DUPLICATES _includes)
    list(REMOVE_DUPLICATES _system_includes)
    set(${OutIncludes} "${_includes}" PARENT_SCOPE)
    set(${OutSystemIncludes} "${_system_includes}" PARENT_SCOPE)
endfunction()

set(_compile_test_targets_file "${CMAKE_CURRENT_BINARY_DIR}/CompileTests/CompileProbeTargets.cmake")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/CompileTests")
file(WRITE "${_compile_test_targets_file}" "")

foreach(_api_target Engine::CoreAPI Engine::RObjectAPI)
    if(TARGET "${_api_target}")
        _telos_collect_compile_probe_includes(
            "${_api_target}" _api_includes _api_system_includes)
        # Bracket quoting preserves drive letters, spaces, and semicolon lists.
        file(APPEND "${_compile_test_targets_file}"
            "add_library(${_api_target} INTERFACE IMPORTED)\\n"
            "set_property(TARGET ${_api_target} PROPERTY INTERFACE_INCLUDE_DIRECTORIES [==[${_api_includes}]==])\\n"
            "set_property(TARGET ${_api_target} PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES [==[${_api_system_includes}]==])\\n"
        )
    endif()
endforeach()

set(_compile_contract_args
    -S "${CMAKE_CURRENT_SOURCE_DIR}/CompileTests"
    -B "${CMAKE_BINARY_DIR}/_tc"
    -G "${CMAKE_GENERATOR}"
    "-DTELOS_SOURCE_ROOT=${CMAKE_SOURCE_DIR}"
    "-DTELOS_COMPILE_TARGETS_FILE=${_compile_test_targets_file}"
    "-DCMAKE_PROJECT_INCLUDE:FILEPATH=${_compile_test_targets_file}"
    "-DCMAKE_CXX_COMPILER:FILEPATH=${CMAKE_CXX_COMPILER}"
    "-DCMAKE_BUILD_TYPE:STRING=${CMAKE_BUILD_TYPE}"
    "-DCMAKE_CXX_STANDARD:STRING=20"
    "-DCMAKE_CXX_STANDARD_REQUIRED:BOOL=ON"
    "-DCMAKE_POLICY_VERSION_MINIMUM:STRING=3.10"
    "-DTELOS_CONFIGURATION=$<CONFIG>"
)
if(CMAKE_GENERATOR_PLATFORM)
    list(APPEND _compile_contract_args -A "${CMAKE_GENERATOR_PLATFORM}")
endif()
if(CMAKE_GENERATOR_TOOLSET)
    list(APPEND _compile_contract_args -T "${CMAKE_GENERATOR_TOOLSET}")
endif()
if(CMAKE_MAKE_PROGRAM)
    list(APPEND _compile_contract_args "-DCMAKE_MAKE_PROGRAM:FILEPATH=${CMAKE_MAKE_PROGRAM}")
endif()
if(CMAKE_TOOLCHAIN_FILE)
    list(APPEND _compile_contract_args "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=${CMAKE_TOOLCHAIN_FILE}")
endif()

add_test(
    NAME "${PARENT_PROJECT_NAME}.CompileContracts"
    COMMAND "${CMAKE_COMMAND}" ${_compile_contract_args}
)
