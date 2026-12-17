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

# Compile-contract regression tests. These are intentionally outside Private/ so the
# module source glob does not compile the expected-failure fixture as part of Tests_Tests.
# Build them as static libraries: only compilation matters, and no module/runtime symbols
# need to be linked into the configure-time probes.
#
# try_compile(SOURCES ...) creates a separate CMake project. Targets and aliases from this
# workspace do not exist in that project, so passing Engine::CoreAPI directly as a link
# library makes CMake generate a target_link_libraries() call for a nonexistent target.
# Recreate small imported INTERFACE targets in the probe project, carrying the flattened
# include directories of the real API targets and their transitive interface dependencies.
function(_telos_collect_compile_probe_includes TargetName OutIncludes)
    set(_VisitedTargets ${ARGN})
    if(TargetName IN_LIST _VisitedTargets)
        set(${OutIncludes} "" PARENT_SCOPE)
        return()
    endif()
    list(APPEND _VisitedTargets "${TargetName}")

    get_target_property(_TargetIncludes "${TargetName}" INTERFACE_INCLUDE_DIRECTORIES)
    if(_TargetIncludes AND NOT _TargetIncludes STREQUAL "_TargetIncludes-NOTFOUND")
        foreach(_IncludeDir IN LISTS _TargetIncludes)
            # Build-interface paths are meaningful in this workspace; install-interface
            # paths and other generator expressions cannot be evaluated in the probe.
            if(_IncludeDir MATCHES "^\\$<BUILD_INTERFACE:(.*)>$")
                list(APPEND _CollectedIncludes "${CMAKE_MATCH_1}")
            elseif(_IncludeDir MATCHES "^\\$<INSTALL_INTERFACE:(.*)>$")
                # Resolve an install-interface include against the verified
                # prefixes registered by the dependency package resolver.
                set(_InstallInclude "${CMAKE_MATCH_1}")
                if(IS_ABSOLUTE "${_InstallInclude}")
                    list(APPEND _CollectedIncludes "${_InstallInclude}")
                else()
                    get_property(_PackagePrefixes GLOBAL PROPERTY TELOS_RESOLVED_PACKAGE_PREFIXES)
                    foreach(_PackagePrefix IN LISTS _PackagePrefixes CMAKE_PREFIX_PATH)
                        if(IS_DIRECTORY "${_PackagePrefix}/${_InstallInclude}")
                            list(APPEND _CollectedIncludes "${_PackagePrefix}/${_InstallInclude}")
                        endif()
                    endforeach()
                endif()
            elseif(NOT _IncludeDir MATCHES "\\$<")
                list(APPEND _CollectedIncludes "${_IncludeDir}")
            endif()
        endforeach()
    endif()

    get_target_property(_TargetDependencies "${TargetName}" INTERFACE_LINK_LIBRARIES)
    if(_TargetDependencies AND NOT _TargetDependencies STREQUAL "_TargetDependencies-NOTFOUND")
        foreach(_Dependency IN LISTS _TargetDependencies)
            # CMake may wrap transitive interface dependencies in LINK_ONLY
            # when a public API target is consumed through a static link
            # interface. Unwrap that target reference before testing/traversing
            # it; otherwise package-provided include directories are silently
            # omitted from the standalone compile probe.
            if(_Dependency MATCHES "^\\$<LINK_ONLY:([^<>]+)>$")
                set(_DependencyTarget "${CMAKE_MATCH_1}")
            else()
                string(GENEX_STRIP "${_Dependency}" _DependencyTarget)
            endif()
            if(TARGET "${_DependencyTarget}")
                _telos_collect_compile_probe_includes("${_DependencyTarget}" _DependencyIncludes ${_VisitedTargets})
                list(APPEND _CollectedIncludes ${_DependencyIncludes})
            endif()
        endforeach()
    endif()

    list(REMOVE_DUPLICATES _CollectedIncludes)
    set(${OutIncludes} "${_CollectedIncludes}" PARENT_SCOPE)
endfunction()

set(_TELOS_COMPILE_TEST_DIR "${CMAKE_CURRENT_BINARY_DIR}/CompileTests")
file(MAKE_DIRECTORY "${_TELOS_COMPILE_TEST_DIR}")
set(_TELOS_COMPILE_TEST_TARGETS_FILE "${_TELOS_COMPILE_TEST_DIR}/CompileProbeTargets.cmake")
file(WRITE "${_TELOS_COMPILE_TEST_TARGETS_FILE}" "")

foreach(_API_TARGET Engine::CoreAPI Engine::RObjectAPI)
    if(TARGET "${_API_TARGET}")
        _telos_collect_compile_probe_includes("${_API_TARGET}" _TELOS_API_INCLUDES)
        # Bracket quoting preserves Windows paths and the semicolon-separated include list.
        file(APPEND "${_TELOS_COMPILE_TEST_TARGETS_FILE}"
            "add_library(${_API_TARGET} INTERFACE IMPORTED)\n"
            "set_property(TARGET ${_API_TARGET} PROPERTY INTERFACE_INCLUDE_DIRECTORIES [==[${_TELOS_API_INCLUDES}]==])\n"
        )
    endif()
endforeach()

set(_TELOS_SAVED_TRY_COMPILE_TARGET_TYPE "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(_TELOS_COMPILE_TEST_FLAGS
    "-DCMAKE_CXX_STANDARD:STRING=20"
    "-DCMAKE_CXX_STANDARD_REQUIRED:BOOL=ON"
    "-DCMAKE_PROJECT_INCLUDE:FILEPATH=${_TELOS_COMPILE_TEST_TARGETS_FILE}"
)

try_compile(
    TELOS_INCOMPLETE_SHARED_HANDLE_COMPILES
    "${_TELOS_COMPILE_TEST_DIR}/IncompleteSharedHandle"
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/CompileTests/IncompleteSharedHandle.cpp"
    LINK_LIBRARIES Engine::CoreAPI
    CMAKE_FLAGS ${_TELOS_COMPILE_TEST_FLAGS}
    OUTPUT_VARIABLE TELOS_INCOMPLETE_SHARED_HANDLE_OUTPUT
)
if(NOT TELOS_INCOMPLETE_SHARED_HANDLE_COMPILES)
    message(FATAL_ERROR
        "[Telos] TSharedPtr must remain usable as an incomplete, non-owning handle. "
        "Compile probe failed:\n${TELOS_INCOMPLETE_SHARED_HANDLE_OUTPUT}")
endif()

try_compile(
    TELOS_R_OBJECT_SHARED_OWNERSHIP_COMPILES
    "${_TELOS_COMPILE_TEST_DIR}/RObjectSharedOwnership"
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/CompileTests/RObjectSharedOwnershipRejected.cpp"
    LINK_LIBRARIES Engine::CoreAPI Engine::RObjectAPI
    CMAKE_FLAGS ${_TELOS_COMPILE_TEST_FLAGS}
    OUTPUT_VARIABLE TELOS_R_OBJECT_SHARED_OWNERSHIP_OUTPUT
)
if(TELOS_R_OBJECT_SHARED_OWNERSHIP_COMPILES)
    message(FATAL_ERROR
        "[Telos] TSharedPtr unexpectedly accepted ownership of an RObject subclass.")
endif()
if(NOT TELOS_R_OBJECT_SHARED_OWNERSHIP_OUTPUT MATCHES
        "RObject subclasses cannot use MakeShared")
    message(FATAL_ERROR
        "[Telos] RObject ownership compile probe failed for an unexpected reason:\n"
        "${TELOS_R_OBJECT_SHARED_OWNERSHIP_OUTPUT}")
endif()

if(_TELOS_SAVED_TRY_COMPILE_TARGET_TYPE)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_TELOS_SAVED_TRY_COMPILE_TARGET_TYPE}")
else()
    unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
endif()
unset(_TELOS_SAVED_TRY_COMPILE_TARGET_TYPE)
unset(_TELOS_COMPILE_TEST_FLAGS)
unset(_TELOS_COMPILE_TEST_TARGETS_FILE)
unset(_TELOS_COMPILE_TEST_DIR)
