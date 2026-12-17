include_guard(GLOBAL)
include(FetchContent)

set(TELOS_DEPENDENCY_CACHE_DIR "${CMAKE_BINARY_DIR}/_telos/dependencies" CACHE PATH
    "Cache directory for verified Telos dependency packages")
set(TELOS_DEPENDENCY_PROVIDER "" CACHE STRING
    "Dependency provider: SOURCE or PACKAGE (empty selects from developer mode)")
set_property(CACHE TELOS_DEPENDENCY_PROVIDER PROPERTY STRINGS "" SOURCE PACKAGE)

function(telos_resolve_dependency NAME)
    set(_one_value VERSION SOURCE_GIT_REPOSITORY SOURCE_GIT_TAG SOURCE_GIT_SHALLOW SOURCE_URL SOURCE_URL_SHA256 SOURCE_SUBDIR SOURCE_SETUP PACKAGE_URL PACKAGE_SHA256)
    set(_multi_value TARGETS SOURCE_OPTIONS SOURCE_GIT_SUBMODULES)
    cmake_parse_arguments(DEP "" "${_one_value}" "${_multi_value}" ${ARGN})
    if(DEP_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "[Telos] Unknown arguments for dependency '${NAME}': ${DEP_UNPARSED_ARGUMENTS}")
    endif()

    foreach(_required VERSION TARGETS)
        if(NOT DEP_${_required})
            message(FATAL_ERROR "[Telos] Dependency '${NAME}' must declare ${_required}.")
        endif()
    endforeach()

    if(TELOS_DEPENDENCY_PROVIDER)
        string(TOUPPER "${TELOS_DEPENDENCY_PROVIDER}" _provider)
    elseif(TELOS_ENGINE_DEVELOPER)
        set(_provider SOURCE)
    else()
        set(_provider PACKAGE)
    endif()
    if(NOT _provider MATCHES "^(SOURCE|PACKAGE)$")
        message(FATAL_ERROR "[Telos] Invalid dependency provider '${_provider}'. Use SOURCE or PACKAGE.")
    endif()

    if(_provider STREQUAL "SOURCE")
        set(_has_git FALSE)
        set(_has_url FALSE)
        if(DEP_SOURCE_GIT_REPOSITORY OR DEP_SOURCE_GIT_TAG)
            if(NOT DEP_SOURCE_GIT_REPOSITORY OR NOT DEP_SOURCE_GIT_TAG)
                message(FATAL_ERROR "[Telos] Dependency '${NAME}' must declare both SOURCE_GIT_REPOSITORY and SOURCE_GIT_TAG.")
            endif()
            set(_has_git TRUE)
        endif()
        if(DEP_SOURCE_URL OR DEP_SOURCE_URL_SHA256)
            if(NOT DEP_SOURCE_URL OR NOT DEP_SOURCE_URL_SHA256)
                message(FATAL_ERROR "[Telos] Dependency '${NAME}' must declare both SOURCE_URL and SOURCE_URL_SHA256.")
            endif()
            set(_has_url TRUE)
            string(LENGTH "${DEP_SOURCE_URL_SHA256}" _source_hash_length)
            if(NOT DEP_SOURCE_URL_SHA256 MATCHES "^[0-9a-fA-F]+$" OR NOT _source_hash_length EQUAL 64)
                message(FATAL_ERROR "[Telos] Dependency '${NAME}' has an invalid source archive SHA-256.")
            endif()
        endif()
        if(_has_git AND _has_url)
            message(FATAL_ERROR "[Telos] Dependency '${NAME}' must declare only one source form: Git or URL archive.")
        elseif(NOT _has_git AND NOT _has_url AND NOT DEP_SOURCE_SETUP)
            message(FATAL_ERROR "[Telos] Dependency '${NAME}' must declare a pinned source or a SOURCE_SETUP callback.")
        endif()

        foreach(_option IN LISTS DEP_SOURCE_OPTIONS)
            if(NOT _option MATCHES "^([^=]+)=(.*)$")
                message(FATAL_ERROR "[Telos] Invalid source option '${_option}'; expected KEY=VALUE.")
            endif()
            set("${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}" CACHE STRING
                "Pinned build option for dependency ${NAME}" FORCE)
        endforeach()

        if(_has_git OR _has_url)
            if(_has_git)
                if(DEP_SOURCE_GIT_SHALLOW STREQUAL "")
                    set(_git_shallow ON)
                else()
                    set(_git_shallow "${DEP_SOURCE_GIT_SHALLOW}")
                endif()
                # The resolver is a function, so this policy setting is scoped to this
                # dependency resolution. NEW makes an explicitly empty submodule list
                # disable checkout instead of requesting every upstream submodule.
                cmake_policy(SET CMP0097 NEW)

                if("SOURCE_GIT_SUBMODULES" IN_LIST DEP_KEYWORDS_MISSING_VALUES)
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
                        GIT_SHALLOW "${_git_shallow}")
                    if(DEP_SOURCE_GIT_SUBMODULES)
                        list(APPEND _fetch_args GIT_SUBMODULES ${DEP_SOURCE_GIT_SUBMODULES})
                    endif()
                    if(DEP_SOURCE_SUBDIR)
                        list(APPEND _fetch_args SOURCE_SUBDIR "${DEP_SOURCE_SUBDIR}")
                    endif()
                    FetchContent_Declare("${NAME}" ${_fetch_args})
                endif()
            else()
                set(_fetch_args
                    URL "${DEP_SOURCE_URL}"
                    URL_HASH "SHA256=${DEP_SOURCE_URL_SHA256}")
                if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
                    list(APPEND _fetch_args DOWNLOAD_EXTRACT_TIMESTAMP ON)
                endif()
                if(DEP_SOURCE_SUBDIR)
                    list(APPEND _fetch_args SOURCE_SUBDIR "${DEP_SOURCE_SUBDIR}")
                endif()
                FetchContent_Declare("${NAME}" ${_fetch_args})
            endif()
            # Keep CMP0097 active through population as well as declaration:
            # FetchContent evaluates the Git submodule options when populating.
            FetchContent_MakeAvailable("${NAME}")
    
            # telos_resolve_dependency() is a function, so FetchContent's
            # <name>_SOURCE_DIR and <name>_BINARY_DIR variables would otherwise
            # disappear when this function returns. Expose them to the declaring
            # project scope as part of the resolver's source-provider contract.
            FetchContent_GetProperties("${NAME}" SOURCE_DIR _source_dir BINARY_DIR _binary_dir)
            set("${NAME}_SOURCE_DIR" "${_source_dir}" PARENT_SCOPE)
            set("${NAME}_BINARY_DIR" "${_binary_dir}" PARENT_SCOPE)
        endif()

        # Some source distributions need a small adapter target that is not
        # provided by their upstream CMake project (for example, a header-only
        # library with no CMake build). Keep that adaptation in the dependency
        # declaration while leaving provider selection and target validation
        # here, shared by every project.
        if(DEP_SOURCE_SETUP)
            if(NOT DEP_SOURCE_SETUP MATCHES "^[A-Za-z_][A-Za-z0-9_]*$" OR
               NOT COMMAND "${DEP_SOURCE_SETUP}")
                message(FATAL_ERROR
                    "[Telos] SOURCE_SETUP '${DEP_SOURCE_SETUP}' for dependency '${NAME}' "
                    "must name a CMake function declared before telos_resolve_dependency().")
            endif()
            if(_has_git OR _has_url)
                FetchContent_GetProperties("${NAME}" SOURCE_DIR _source_dir BINARY_DIR _binary_dir)
            else()
                set(_source_dir "")
                set(_binary_dir "")
            endif()
            cmake_language(CALL "${DEP_SOURCE_SETUP}" "${NAME}" "${_source_dir}" "${_binary_dir}")
        endif()
    else()
        if(NOT DEP_PACKAGE_URL OR NOT DEP_PACKAGE_SHA256)
            message(FATAL_ERROR "[Telos] Dependency '${NAME}' has no package URL and SHA-256. Normal builds never fall back to source builds.")
        endif()
        string(LENGTH "${DEP_PACKAGE_SHA256}" _hash_length)
        if(NOT DEP_PACKAGE_SHA256 MATCHES "^[0-9a-fA-F]+$" OR NOT _hash_length EQUAL 64)
            message(FATAL_ERROR "[Telos] Dependency '${NAME}' has an invalid package SHA-256.")
        endif()

        set(_package_root "${TELOS_DEPENDENCY_CACHE_DIR}/${NAME}/${DEP_VERSION}/${DEP_PACKAGE_SHA256}")
        set(_archive "${_package_root}/package.zip")
        set(_extract_dir "${_package_root}/extracted")
        file(MAKE_DIRECTORY "${_package_root}")
        if(EXISTS "${_archive}")
            file(SHA256 "${_archive}" _cached_hash)
            if(NOT _cached_hash STREQUAL DEP_PACKAGE_SHA256)
                file(REMOVE "${_archive}")
            endif()
        endif()
        if(NOT EXISTS "${_archive}")
            file(DOWNLOAD "${DEP_PACKAGE_URL}" "${_archive}"
                EXPECTED_HASH "SHA256=${DEP_PACKAGE_SHA256}"
                TLS_VERIFY ON SHOW_PROGRESS STATUS _download_status)
            list(GET _download_status 0 _download_code)
            if(NOT _download_code EQUAL 0)
                list(GET _download_status 1 _download_message)
                file(REMOVE "${_archive}")
                message(FATAL_ERROR "[Telos] Could not download package for '${NAME}': ${_download_message}")
            endif()
        endif()
        if(NOT EXISTS "${_extract_dir}/TelosDependency.cmake")
            file(REMOVE_RECURSE "${_extract_dir}")
            file(MAKE_DIRECTORY "${_extract_dir}")
            file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${_extract_dir}")
        endif()
        set(_manifest "${_extract_dir}/TelosDependency.json")
        if(NOT EXISTS "${_manifest}")
            message(FATAL_ERROR "[Telos] Package for '${NAME}' is missing root TelosDependency.json.")
        endif()
        if(NOT EXISTS "${_extract_dir}/TelosDependency.cmake")
            message(FATAL_ERROR "[Telos] Package for '${NAME}' is missing root TelosDependency.cmake.")
        endif()

        file(READ "${_manifest}" _manifest_json)
        foreach(_field schema_version name version platform architecture configuration compiler_abi targets)
            string(JSON _manifest_${_field} ERROR_VARIABLE _json_error GET "${_manifest_json}" "${_field}")
            if(_json_error)
                message(FATAL_ERROR "[Telos] Package manifest for '${NAME}' has no valid '${_field}' field: ${_json_error}")
            endif()
        endforeach()
        if(NOT _manifest_schema_version EQUAL 1)
            message(FATAL_ERROR "[Telos] Package for '${NAME}' uses unsupported manifest schema '${_manifest_schema_version}'.")
        endif()
        if(NOT _manifest_name STREQUAL NAME OR NOT _manifest_version STREQUAL DEP_VERSION)
            message(FATAL_ERROR "[Telos] Package identity mismatch: expected '${NAME}' version '${DEP_VERSION}', got '${_manifest_name}' version '${_manifest_version}'.")
        endif()
        if(NOT _manifest_platform STREQUAL CMAKE_SYSTEM_NAME OR
           NOT _manifest_architecture STREQUAL CMAKE_SYSTEM_PROCESSOR)
            message(FATAL_ERROR
                "[Telos] Package '${NAME}' targets ${_manifest_platform}/${_manifest_architecture}, "
                "but this build targets ${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR}.")
        endif()

        set(_expected_compiler_abi "${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}")
        if(NOT _manifest_compiler_abi STREQUAL _expected_compiler_abi)
            message(FATAL_ERROR
                "[Telos] Package '${NAME}' was built for compiler ABI '${_manifest_compiler_abi}', "
                "but this build uses '${_expected_compiler_abi}'.")
        endif()

        if(CMAKE_CONFIGURATION_TYPES)
            if(NOT _manifest_configuration STREQUAL "Any")
                message(FATAL_ERROR
                    "[Telos] Multi-configuration builds require an 'Any' package for '${NAME}', "
                    "not '${_manifest_configuration}'.")
            endif()
        elseif(CMAKE_BUILD_TYPE AND
               NOT _manifest_configuration STREQUAL "Any" AND
               NOT _manifest_configuration STREQUAL CMAKE_BUILD_TYPE)
            message(FATAL_ERROR
                "[Telos] Package '${NAME}' configuration '${_manifest_configuration}' "
                "does not match CMAKE_BUILD_TYPE '${CMAKE_BUILD_TYPE}'.")
        endif()

        string(JSON _manifest_target_count LENGTH "${_manifest_json}" targets)
        foreach(_target IN LISTS DEP_TARGETS)
            set(_target_found FALSE)
            if(_manifest_target_count GREATER 0)
                math(EXPR _target_last "${_manifest_target_count} - 1")
                foreach(_index RANGE 0 ${_target_last})
                    string(JSON _manifest_target GET "${_manifest_json}" targets ${_index})
                    if(_manifest_target STREQUAL _target)
                        set(_target_found TRUE)
                        break()
                    endif()
                endforeach()
            endif()
            if(NOT _target_found)
                message(FATAL_ERROR "[Telos] Package manifest for '${NAME}' does not declare required target '${_target}'.")
            endif()
        endforeach()

        # Make previously resolved package prefixes visible to CONFIG-mode
        # find_package calls emitted by dependent package configurations.
        get_property(_resolved_package_prefixes GLOBAL PROPERTY
            TELOS_RESOLVED_PACKAGE_PREFIXES)
        if(_resolved_package_prefixes)
            list(PREPEND CMAKE_PREFIX_PATH ${_resolved_package_prefixes})
        endif()

        include("${_extract_dir}/TelosDependency.cmake")

        list(APPEND _resolved_package_prefixes "${_extract_dir}")
        list(REMOVE_DUPLICATES _resolved_package_prefixes)
        set_property(GLOBAL PROPERTY TELOS_RESOLVED_PACKAGE_PREFIXES
            "${_resolved_package_prefixes}")
    endif()

    foreach(_target IN LISTS DEP_TARGETS)
        if(NOT TARGET "${_target}")
            message(FATAL_ERROR "[Telos] ${_provider} provider for dependency '${NAME}' did not define target '${_target}'.")
        endif()
    endforeach()
    set_property(GLOBAL APPEND PROPERTY TELOS_RESOLVED_DEPENDENCIES "${NAME}")
    set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_PROVIDER" "${_provider}")
endfunction()
