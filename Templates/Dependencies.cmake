include_guard(GLOBAL)
include(FetchContent)

# Every external dependency follows one source-acquisition path. A dependency
# is either fetched from a pinned Git revision, fetched from a hash-verified
# source archive, or supplied by a declaration-owned setup callback (for host
# SDKs such as LLVM). The resolver never selects between source and binary
# package providers.
function(telos_resolve_dependency NAME)
    set(_one_value VERSION SOURCE_GIT_REPOSITORY SOURCE_GIT_TAG SOURCE_GIT_SHALLOW
        SOURCE_URL SOURCE_URL_SHA256 SOURCE_SUBDIR SOURCE_SETUP)
    set(_multi_value TARGETS SOURCE_OPTIONS SOURCE_GIT_SUBMODULES)
    cmake_parse_arguments(DEP "" "${_one_value}" "${_multi_value}" ${ARGN})

    if(DEP_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "[Telos] Unknown arguments for dependency '${NAME}': ${DEP_UNPARSED_ARGUMENTS}")
    endif()

    foreach(_required VERSION TARGETS)
        if(NOT DEP_${_required})
            message(FATAL_ERROR "[Telos] Dependency '${NAME}' must declare ${_required}.")
        endif()
    endforeach()

    set(_has_git FALSE)
    set(_has_url FALSE)
    if(DEP_SOURCE_GIT_REPOSITORY OR DEP_SOURCE_GIT_TAG)
        if(NOT DEP_SOURCE_GIT_REPOSITORY OR NOT DEP_SOURCE_GIT_TAG)
            message(FATAL_ERROR
                "[Telos] Dependency '${NAME}' must declare both SOURCE_GIT_REPOSITORY and SOURCE_GIT_TAG.")
        endif()
        set(_has_git TRUE)
    endif()

    if(DEP_SOURCE_URL OR DEP_SOURCE_URL_SHA256)
        if(NOT DEP_SOURCE_URL OR NOT DEP_SOURCE_URL_SHA256)
            message(FATAL_ERROR
                "[Telos] Dependency '${NAME}' must declare both SOURCE_URL and SOURCE_URL_SHA256.")
        endif()
        string(LENGTH "${DEP_SOURCE_URL_SHA256}" _source_hash_length)
        if(NOT DEP_SOURCE_URL_SHA256 MATCHES "^[0-9a-fA-F]+$" OR
           NOT _source_hash_length EQUAL 64)
            message(FATAL_ERROR
                "[Telos] Dependency '${NAME}' has an invalid source archive SHA-256.")
        endif()
        set(_has_url TRUE)
    endif()

    if(_has_git AND _has_url)
        message(FATAL_ERROR
            "[Telos] Dependency '${NAME}' must declare only one source form: Git or URL archive.")
    elseif(NOT _has_git AND NOT _has_url AND NOT DEP_SOURCE_SETUP)
        message(FATAL_ERROR
            "[Telos] Dependency '${NAME}' must declare a pinned source or a SOURCE_SETUP callback.")
    endif()

    foreach(_option IN LISTS DEP_SOURCE_OPTIONS)
        if(NOT _option MATCHES "^([^=]+)=(.*)$")
            message(FATAL_ERROR
                "[Telos] Invalid source option '${_option}'; expected KEY=VALUE.")
        endif()
        set("${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}" CACHE STRING
            "Pinned build option for dependency ${NAME}" FORCE)
    endforeach()

    if(_has_git)
        if(DEP_SOURCE_GIT_SHALLOW STREQUAL "")
            set(_git_shallow ON)
        else()
            set(_git_shallow "${DEP_SOURCE_GIT_SHALLOW}")
        endif()

        # NEW makes an explicitly empty submodule list disable checkout instead
        # of requesting every upstream submodule.
        cmake_policy(SET CMP0097 NEW)

        if("SOURCE_GIT_SUBMODULES" IN_LIST DEP_KEYWORDS_MISSING_VALUES)
            # Preserve the empty argument directly. Appending it to a CMake
            # list drops the value and accidentally enables every upstream
            # submodule (some are SSH-only test repositories).
            if(DEP_SOURCE_SUBDIR)
                FetchContent_Declare("${NAME}"
                    GIT_REPOSITORY "${DEP_SOURCE_GIT_REPOSITORY}"
                    GIT_TAG "${DEP_SOURCE_GIT_TAG}"
                    GIT_SHALLOW "${_git_shallow}"
                    GIT_SUBMODULES ""
                    SOURCE_SUBDIR "${DEP_SOURCE_SUBDIR}")
            else()
                FetchContent_Declare("${NAME}"
                    GIT_REPOSITORY "${DEP_SOURCE_GIT_REPOSITORY}"
                    GIT_TAG "${DEP_SOURCE_GIT_TAG}"
                    GIT_SHALLOW "${_git_shallow}"
                    GIT_SUBMODULES "")
            endif()
        else()
            set(_fetch_args
                GIT_REPOSITORY "${DEP_SOURCE_GIT_REPOSITORY}"
                GIT_TAG "${DEP_SOURCE_GIT_TAG}"
                GIT_SHALLOW "${_git_shallow}"
            )
            if(DEP_SOURCE_GIT_SUBMODULES)
                list(APPEND _fetch_args GIT_SUBMODULES ${DEP_SOURCE_GIT_SUBMODULES})
            endif()
            if(DEP_SOURCE_SUBDIR)
                list(APPEND _fetch_args SOURCE_SUBDIR "${DEP_SOURCE_SUBDIR}")
            endif()
            FetchContent_Declare("${NAME}" ${_fetch_args})
        endif()
    elseif(_has_url)
        set(_fetch_args
            URL "${DEP_SOURCE_URL}"
            URL_HASH "SHA256=${DEP_SOURCE_URL_SHA256}"
        )
        if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
            list(APPEND _fetch_args DOWNLOAD_EXTRACT_TIMESTAMP ON)
        endif()
        if(DEP_SOURCE_SUBDIR)
            list(APPEND _fetch_args SOURCE_SUBDIR "${DEP_SOURCE_SUBDIR}")
        endif()
        FetchContent_Declare("${NAME}" ${_fetch_args})
    endif()

    if(_has_git OR _has_url)
        # Keep CMP0097 active through population as well as declaration:
        # FetchContent evaluates Git submodule options while populating.
        FetchContent_MakeAvailable("${NAME}")
        FetchContent_GetProperties("${NAME}" SOURCE_DIR _source_dir BINARY_DIR _binary_dir)
    else()
        set(_source_dir "")
        set(_binary_dir "")
    endif()

    # A declaration may adapt a source distribution that does not expose the
    # required public target itself, or discover a host SDK without fetching
    # source. This is dependency-owned setup, not a second acquisition system.
    if(DEP_SOURCE_SETUP)
        if(NOT DEP_SOURCE_SETUP MATCHES "^[A-Za-z_][A-Za-z0-9_]*$" OR
           NOT COMMAND "${DEP_SOURCE_SETUP}")
            message(FATAL_ERROR
                "[Telos] SOURCE_SETUP '${DEP_SOURCE_SETUP}' for dependency '${NAME}' "
                "must name a CMake function declared before telos_resolve_dependency().")
        endif()
        cmake_language(CALL "${DEP_SOURCE_SETUP}" "${NAME}" "${_source_dir}" "${_binary_dir}")
    endif()

    # Preserve populated directories for dependency-specific build integration.
    set("${NAME}_SOURCE_DIR" "${_source_dir}" PARENT_SCOPE)
    set("${NAME}_BINARY_DIR" "${_binary_dir}" PARENT_SCOPE)

    foreach(_target IN LISTS DEP_TARGETS)
        if(NOT TARGET "${_target}")
            message(FATAL_ERROR
                "[Telos] Source dependency '${NAME}' did not define required target '${_target}'.")
        endif()
    endforeach()

    set_property(GLOBAL APPEND PROPERTY TELOS_RESOLVED_DEPENDENCIES "${NAME}")
    set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_VERSION" "${DEP_VERSION}")
endfunction()
