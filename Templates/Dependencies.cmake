include_guard(GLOBAL)
include(FetchContent)

# Keep verified packages outside the checkout on Windows. A per-user cache root
# makes dependency include paths independent of repository and build-directory depth,
# and allows separate build configurations to reuse the same content-addressed packages.
set(_telos_dependency_cache_dir_build_local "${CMAKE_BINARY_DIR}/_t")
set(_telos_dependency_cache_dir_previous "${CMAKE_BINARY_DIR}/_telos/p")
set(_telos_dependency_cache_dir_legacy "${CMAKE_BINARY_DIR}/_telos/dependencies")
if(CMAKE_HOST_WIN32)
    if(DEFINED ENV{LOCALAPPDATA} AND NOT "$ENV{LOCALAPPDATA}" STREQUAL "")
        string(REPLACE "\\" "/" _telos_dependency_user_cache_root "$ENV{LOCALAPPDATA}")
    elseif(DEFINED ENV{TEMP} AND NOT "$ENV{TEMP}" STREQUAL "")
        string(REPLACE "\\" "/" _telos_dependency_user_cache_root "$ENV{TEMP}")
    elseif(DEFINED TELOS_DEPENDENCY_CACHE_DIR AND
           NOT TELOS_DEPENDENCY_CACHE_DIR STREQUAL "")
        string(REPLACE "\\" "/" _telos_dependency_user_cache_root "${TELOS_DEPENDENCY_CACHE_DIR}")
    else()
        message(FATAL_ERROR
            "[Telos] Cannot determine a short per-user dependency cache location. "
            "Set LOCALAPPDATA or TEMP, or explicitly set TELOS_DEPENDENCY_CACHE_DIR.")
    endif()
    set(_telos_dependency_cache_dir_default
        "${_telos_dependency_user_cache_root}/TelosEngine/Dependencies")
else()
    set(_telos_dependency_cache_dir_default "${_telos_dependency_cache_dir_build_local}")
endif()

set(_telos_dependency_cache_migrate FALSE)
if(NOT DEFINED TELOS_DEPENDENCY_CACHE_DIR OR
   TELOS_DEPENDENCY_CACHE_DIR STREQUAL "" OR
   TELOS_DEPENDENCY_CACHE_DIR STREQUAL "${_telos_dependency_cache_dir_previous}" OR
   TELOS_DEPENDENCY_CACHE_DIR STREQUAL "${_telos_dependency_cache_dir_legacy}")
    set(_telos_dependency_cache_migrate TRUE)
elseif(CMAKE_HOST_WIN32 AND
       NOT _telos_dependency_cache_dir_default STREQUAL _telos_dependency_cache_dir_build_local AND
       TELOS_DEPENDENCY_CACHE_DIR STREQUAL _telos_dependency_cache_dir_build_local)
    # Migrate the previous build-local _t cache when moving to the shared user cache.
    set(_telos_dependency_cache_migrate TRUE)
endif()

if(_telos_dependency_cache_migrate)
    # Reuse old ZIP archives when possible, but always extract into the selected
    # cache root. Old extracted trees may still contain overlong absolute paths.
    set(TELOS_DEPENDENCY_LEGACY_CACHE_DIRS
        "${_telos_dependency_cache_dir_previous};${_telos_dependency_cache_dir_legacy}")
    if(CMAKE_HOST_WIN32 AND
       NOT _telos_dependency_cache_dir_default STREQUAL _telos_dependency_cache_dir_build_local)
        list(PREPEND TELOS_DEPENDENCY_LEGACY_CACHE_DIRS
            "${_telos_dependency_cache_dir_build_local}")
    endif()
    set(TELOS_DEPENDENCY_CACHE_DIR "${_telos_dependency_cache_dir_default}" CACHE PATH
        "Cache directory for verified Telos dependency packages" FORCE)
else()
    # Preserve an explicitly selected cache root.
    set(TELOS_DEPENDENCY_CACHE_DIR "${_telos_dependency_cache_dir_default}" CACHE PATH
        "Cache directory for verified Telos dependency packages")
endif()
unset(_telos_dependency_cache_dir_default)
unset(_telos_dependency_cache_dir_build_local)
unset(_telos_dependency_cache_dir_previous)
unset(_telos_dependency_cache_dir_legacy)
unset(_telos_dependency_user_cache_root)
unset(_telos_dependency_cache_migrate)
set(TELOS_DEPENDENCY_PROVIDER "" CACHE STRING
    "Dependency provider: SOURCE or PACKAGE (defaults from engine developer mode)")
set_property(CACHE TELOS_DEPENDENCY_PROVIDER PROPERTY STRINGS "" SOURCE PACKAGE)

# MSVC reports a four-part compiler version, but the first two components identify
# the MSVC toolset ABI family (_MSC_VER). Servicing build/revision increments within
# that family do not change the package ABI for our non-LTCG dependency archives.
# Keep other compiler families exact until their compatibility rules are defined.
function(_telos_dependency_compiler_abis_compatible PACKAGE_ABI REQUESTED_ABI OUT_COMPATIBLE)
    set(_compatible FALSE)
    if("${PACKAGE_ABI}" STREQUAL "Any" OR
       "${PACKAGE_ABI}" STREQUAL "${REQUESTED_ABI}")
        set(_compatible TRUE)
    else()
        set(_package_family "")
        set(_requested_family "")
        if("${PACKAGE_ABI}" MATCHES "^MSVC-([0-9]+)\\.([0-9]+)\\.[0-9]+\\.[0-9]+$")
            set(_package_family "MSVC-${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
        endif()
        if("${REQUESTED_ABI}" MATCHES "^MSVC-([0-9]+)\\.([0-9]+)\\.[0-9]+\\.[0-9]+$")
            set(_requested_family "MSVC-${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
        endif()
        if(NOT _package_family STREQUAL "" AND
           _package_family STREQUAL _requested_family)
            set(_compatible TRUE)
        endif()
    endif()
    set(${OUT_COMPATIBLE} "${_compatible}" PARENT_SCOPE)
endfunction()

function(_telos_find_locked_dependency_package NAME VERSION OUT_URL OUT_SHA256)
    set(_lock_file "${CMAKE_SOURCE_DIR}/Dependencies.lock.json")
    if(NOT EXISTS "${_lock_file}")
        message(FATAL_ERROR
            "[Telos] The prebuilt dependency lock file is missing: ${_lock_file}. "
            "This checkout does not yet contain published binary dependencies. "
            "Use an engine-developer build to build dependencies from source, or update "
            "to a checkout whose dependency packages have been published.")
    endif()

    file(READ "${_lock_file}" _lock_json)
    string(JSON _schema_version ERROR_VARIABLE _lock_error GET "${_lock_json}" schema_version)
    if(_lock_error OR NOT _schema_version EQUAL 1)
        message(FATAL_ERROR "[Telos] Invalid dependency lock file '${_lock_file}'.")
    endif()
    string(JSON _package_count ERROR_VARIABLE _lock_error LENGTH "${_lock_json}" packages)
    if(_lock_error)
        message(FATAL_ERROR "[Telos] Dependency lock file '${_lock_file}' has no packages array.")
    endif()

    set(_requested_platform "${CMAKE_SYSTEM_NAME}")
    set(_requested_architecture "${CMAKE_SYSTEM_PROCESSOR}")
    set(_requested_compiler_abi "${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}")

    set(_best_score -1)
    set(_best_url "")
    set(_best_sha256 "")
    if(_package_count GREATER 0)
        math(EXPR _last_package "${_package_count} - 1")
        foreach(_index RANGE 0 ${_last_package})
            foreach(_field name version platform architecture compiler_abi configuration url sha256)
                string(JSON _entry_${_field} ERROR_VARIABLE _field_error
                    GET "${_lock_json}" packages ${_index} "${_field}")
                if(_field_error)
                    message(FATAL_ERROR
                        "[Telos] Package entry ${_index} in '${_lock_file}' is missing '${_field}'.")
                endif()
            endforeach()

            if(NOT _entry_name STREQUAL "${NAME}" OR
               NOT _entry_version STREQUAL "${VERSION}")
                continue()
            endif()

            if(NOT _entry_platform STREQUAL "Any" AND
               NOT _entry_platform STREQUAL "${_requested_platform}")
                continue()
            endif()
            if(NOT _entry_architecture STREQUAL "Any" AND
               NOT _entry_architecture STREQUAL "${_requested_architecture}")
                continue()
            endif()
            _telos_dependency_compiler_abis_compatible(
                "${_entry_compiler_abi}" "${_requested_compiler_abi}" _compiler_abi_compatible)
            if(NOT _compiler_abi_compatible)
                continue()
            endif()

            if(CMAKE_CONFIGURATION_TYPES)
                if(NOT _entry_configuration STREQUAL "Any")
                    continue()
                endif()
            elseif(CMAKE_BUILD_TYPE AND
                   NOT _entry_configuration STREQUAL "Any" AND
                   NOT _entry_configuration STREQUAL "${CMAKE_BUILD_TYPE}")
                continue()
            endif()

            string(LENGTH "${_entry_sha256}" _hash_length)
            if(NOT _entry_sha256 MATCHES "^[0-9a-fA-F]+$" OR NOT _hash_length EQUAL 64)
                message(FATAL_ERROR
                    "[Telos] Dependency lock entry for '${NAME}' has an invalid SHA-256.")
            endif()

            set(_score 0)
            if(_entry_platform STREQUAL "${_requested_platform}")
                math(EXPR _score "${_score} + 1")
            endif()
            if(_entry_architecture STREQUAL "${_requested_architecture}")
                math(EXPR _score "${_score} + 1")
            endif()
            if(_entry_compiler_abi STREQUAL "${_requested_compiler_abi}")
                math(EXPR _score "${_score} + 1")
            endif()
            if(_entry_configuration STREQUAL "${CMAKE_BUILD_TYPE}")
                math(EXPR _score "${_score} + 1")
            endif()

            if(_score GREATER _best_score)
                set(_best_score "${_score}")
                set(_best_url "${_entry_url}")
                set(_best_sha256 "${_entry_sha256}")
            endif()
        endforeach()
    endif()

    if(_best_score LESS 0)
        message(FATAL_ERROR
            "[Telos] No prebuilt package is published for dependency '${NAME}' version '${VERSION}' "
            "on ${_requested_platform}/${_requested_architecture}, compiler ABI "
            "'${_requested_compiler_abi}', configuration '${CMAKE_BUILD_TYPE}'. "
            "Build dependencies from source with TELOS_ENGINE_DEVELOPER=ON or publish a "
            "package for this toolchain.")
    endif()

    if(NOT _best_url MATCHES "^https://|^file://")
        message(FATAL_ERROR
            "[Telos] Dependency lock entry for '${NAME}' has an unsupported package URL '${_best_url}'.")
    endif()

    set(${OUT_URL} "${_best_url}" PARENT_SCOPE)
    set(${OUT_SHA256} "${_best_sha256}" PARENT_SCOPE)
endfunction()

function(_telos_resolve_prebuilt_dependency NAME VERSION TARGETS)
    _telos_find_locked_dependency_package("${NAME}" "${VERSION}" _package_url _package_sha256)

    # Keep the extraction path short enough for deeply nested public headers
    # on Windows. A 96-bit prefix is a compact cache key; the marker and archive
    # SHA-256 check below detect any prefix collision or stale/corrupt archive.
    string(SUBSTRING "${_package_sha256}" 0 24 _package_cache_key)
    set(_package_root "${TELOS_DEPENDENCY_CACHE_DIR}/${_package_cache_key}")
    set(_archive "${_package_root}/package.zip")
    set(_extract_dir "${_package_root}/extracted")
    set(_hash_marker "${_package_root}/package.sha256")
    if(CMAKE_HOST_WIN32)
        string(LENGTH "${_archive}" _archive_file_path_length)
        if(_archive_file_path_length GREATER 240)
            message(FATAL_ERROR
                "[Telos] Dependency cache path for '${NAME}' is too long "
                "(${_archive_file_path_length} characters): '${_archive}'. "
                "Choose a shorter TELOS_DEPENDENCY_CACHE_DIR.")
        endif()
    endif()
    file(MAKE_DIRECTORY "${_package_root}")

    # The Windows package cache is shared between build directories. Serialize
    # download, verification, and extraction for each content-addressed package.
    file(LOCK "${_package_root}.lock" GUARD FUNCTION TIMEOUT 600
        RESULT_VARIABLE _cache_lock_result)
    if(NOT _cache_lock_result STREQUAL "0")
        message(FATAL_ERROR
            "[Telos] Could not acquire the dependency cache lock for '${NAME}': "
            "${_cache_lock_result}")
    endif()

    if(EXISTS "${_hash_marker}")
        file(READ "${_hash_marker}" _marked_hash)
        string(STRIP "${_marked_hash}" _marked_hash)
        if(NOT _marked_hash STREQUAL "${_package_sha256}")
            message(FATAL_ERROR
                "[Telos] Dependency cache-key collision at '${_package_root}'. "
                "Remove this cache directory and configure again.")
        endif()
    endif()

    # Reuse ZIPs from either prior default layout, but always extract into the
    # new short path. Reusing an old extracted tree would preserve the long paths.
    if(TELOS_DEPENDENCY_LEGACY_CACHE_DIRS AND NOT EXISTS "${_archive}")
        foreach(_legacy_cache_root IN LISTS TELOS_DEPENDENCY_LEGACY_CACHE_DIRS)
            # The immediately previous _t layout used a 24-character key; older
            # layouts used the full digest or a name/version/digest hierarchy.
            set(_legacy_archive
                "${_legacy_cache_root}/${_package_cache_key}/package.zip")
            if(NOT EXISTS "${_legacy_archive}")
                set(_legacy_archive
                    "${_legacy_cache_root}/${_package_sha256}/package.zip")
            endif()
            if(NOT EXISTS "${_legacy_archive}")
                set(_legacy_archive
                    "${_legacy_cache_root}/${NAME}/${VERSION}/${_package_sha256}/package.zip")
            endif()
            if(EXISTS "${_legacy_archive}")
                file(COPY_FILE "${_legacy_archive}" "${_archive}")
                break()
            endif()
        endforeach()
    endif()

    if(EXISTS "${_archive}")
        file(SHA256 "${_archive}" _cached_hash)
        if(NOT _cached_hash STREQUAL "${_package_sha256}")
            file(REMOVE "${_archive}")
            file(REMOVE_RECURSE "${_extract_dir}")
        endif()
    endif()

    if(NOT EXISTS "${_archive}")
        file(DOWNLOAD "${_package_url}" "${_archive}"
            EXPECTED_HASH "SHA256=${_package_sha256}"
            TLS_VERIFY ON
            SHOW_PROGRESS
            STATUS _download_status)
        list(GET _download_status 0 _download_code)
        if(NOT _download_code EQUAL 0)
            list(GET _download_status 1 _download_message)
            file(REMOVE "${_archive}")
            message(FATAL_ERROR
                "[Telos] Could not download prebuilt package for '${NAME}': ${_download_message}")
        endif()
    endif()

    # Inspect the archive before extraction. This catches paths that would exceed
    # the traditional Windows path budget before the filesystem/compiler sees them.
    if(CMAKE_HOST_WIN32)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E tar tf "${_archive}"
            RESULT_VARIABLE _archive_list_result
            OUTPUT_VARIABLE _archive_entries
            ERROR_VARIABLE _archive_list_error)
        if(NOT _archive_list_result STREQUAL "0")
            message(FATAL_ERROR
                "[Telos] Could not inspect the dependency archive for '${NAME}': "
                "${_archive_list_error}")
        endif()

        string(REPLACE "\r\n" "\n" _archive_entries "${_archive_entries}")
        string(REPLACE "\n" ";" _archive_entries "${_archive_entries}")
        foreach(_archive_entry IN LISTS _archive_entries)
            if(_archive_entry STREQUAL "")
                continue()
            endif()
            string(REPLACE "\\" "/" _archive_entry "${_archive_entry}")
            if(_archive_entry MATCHES "^/" OR
               _archive_entry MATCHES "^[A-Za-z]:" OR
               _archive_entry MATCHES "(^|/)\\.\\.(/|$)")
                message(FATAL_ERROR
                    "[Telos] Dependency archive for '${NAME}' contains an unsafe path: "
                    "'${_archive_entry}'.")
            endif()

            string(LENGTH "${_extract_dir}/${_archive_entry}" _expanded_path_length)
            if(_expanded_path_length GREATER 240)
                message(FATAL_ERROR
                    "[Telos] Dependency archive for '${NAME}' contains a path that would be "
                    "${_expanded_path_length} characters after extraction, exceeding the "
                    "240-character Windows safety budget: '${_archive_entry}'. "
                    "Choose a shorter TELOS_DEPENDENCY_CACHE_DIR. The archive was not extracted.")
            endif()
        endforeach()
    endif()

    file(WRITE "${_hash_marker}" "${_package_sha256}\n")

    if(NOT EXISTS "${_extract_dir}/TelosDependency.cmake" OR
       NOT EXISTS "${_extract_dir}/TelosDependency.json")
        file(REMOVE_RECURSE "${_extract_dir}")
        file(MAKE_DIRECTORY "${_extract_dir}")
        file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${_extract_dir}")
    endif()

    set(_manifest "${_extract_dir}/TelosDependency.json")
    if(NOT EXISTS "${_manifest}" OR NOT EXISTS "${_extract_dir}/TelosDependency.cmake")
        message(FATAL_ERROR "[Telos] Package for '${NAME}' is missing its manifest or CMake entry point.")
    endif()

    file(READ "${_manifest}" _manifest_json)
    foreach(_field schema_version name version platform architecture configuration compiler_abi targets)
        string(JSON _manifest_${_field} ERROR_VARIABLE _json_error
            GET "${_manifest_json}" "${_field}")
        if(_json_error)
            message(FATAL_ERROR
                "[Telos] Package manifest for '${NAME}' has no valid '${_field}' field: ${_json_error}")
        endif()
    endforeach()

    if(NOT _manifest_schema_version EQUAL 1)
        message(FATAL_ERROR "[Telos] Package for '${NAME}' uses unsupported manifest schema '${_manifest_schema_version}'.")
    endif()
    if(NOT _manifest_name STREQUAL "${NAME}" OR
       NOT _manifest_version STREQUAL "${VERSION}")
        message(FATAL_ERROR
            "[Telos] Package identity mismatch: expected '${NAME}' version '${VERSION}', "
            "got '${_manifest_name}' version '${_manifest_version}'.")
    endif()

    if(NOT _manifest_platform STREQUAL "Any" AND
       NOT _manifest_platform STREQUAL "${CMAKE_SYSTEM_NAME}")
        message(FATAL_ERROR "[Telos] Package '${NAME}' platform '${_manifest_platform}' is incompatible with '${CMAKE_SYSTEM_NAME}'.")
    endif()
    if(NOT _manifest_architecture STREQUAL "Any" AND
       NOT _manifest_architecture STREQUAL "${CMAKE_SYSTEM_PROCESSOR}")
        message(FATAL_ERROR "[Telos] Package '${NAME}' architecture '${_manifest_architecture}' is incompatible with '${CMAKE_SYSTEM_PROCESSOR}'.")
    endif()

    set(_expected_compiler_abi "${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}")
    _telos_dependency_compiler_abis_compatible(
        "${_manifest_compiler_abi}" "${_expected_compiler_abi}" _manifest_compiler_abi_compatible)
    if(NOT _manifest_compiler_abi_compatible)
        message(FATAL_ERROR
            "[Telos] Package '${NAME}' was built for compiler ABI '${_manifest_compiler_abi}', "
            "but this build uses incompatible compiler ABI '${_expected_compiler_abi}'.")
    endif()

    if(CMAKE_CONFIGURATION_TYPES)
        if(NOT _manifest_configuration STREQUAL "Any")
            message(FATAL_ERROR
                "[Telos] Multi-configuration builds require an 'Any' package for '${NAME}', "
                "not '${_manifest_configuration}'.")
        endif()
    elseif(CMAKE_BUILD_TYPE AND
           NOT _manifest_configuration STREQUAL "Any" AND
           NOT _manifest_configuration STREQUAL "${CMAKE_BUILD_TYPE}")
        message(FATAL_ERROR
            "[Telos] Package '${NAME}' configuration '${_manifest_configuration}' "
            "does not match CMAKE_BUILD_TYPE '${CMAKE_BUILD_TYPE}'.")
    endif()

    string(JSON _manifest_target_count LENGTH "${_manifest_json}" targets)
    foreach(_target IN LISTS TARGETS)
        set(_target_found FALSE)
        if(_manifest_target_count GREATER 0)
            math(EXPR _target_last "${_manifest_target_count} - 1")
            foreach(_index RANGE 0 ${_target_last})
                string(JSON _manifest_target GET "${_manifest_json}" targets ${_index})
                if(_manifest_target STREQUAL "${_target}")
                    set(_target_found TRUE)
                    break()
                endif()
            endforeach()
        endif()
        if(NOT _target_found)
            message(FATAL_ERROR
                "[Telos] Package manifest for '${NAME}' does not declare required target '${_target}'.")
        endif()
    endforeach()

    # Package configs may find previously resolved package prerequisites (for
    # example, RmlUi's FreeType dependency) using ordinary find_package calls.
    get_property(_resolved_package_prefixes GLOBAL PROPERTY
        TELOS_RESOLVED_PACKAGE_PREFIXES)
    if(_resolved_package_prefixes)
        list(PREPEND CMAKE_PREFIX_PATH ${_resolved_package_prefixes})
    endif()

    include("${_extract_dir}/TelosDependency.cmake")

    # Imported targets are directory-scoped unless explicitly promoted. Packages
    # are resolved from the Engine subdirectory, while public module interfaces
    # are consumed by sibling projects (for example Tests). Promote the complete
    # target set declared by the verified package manifest so those consumers can
    # resolve transitive package targets and inspect their usage requirements.
    if(_manifest_target_count GREATER 0)
        math(EXPR _manifest_target_last "${_manifest_target_count} - 1")
        foreach(_index RANGE 0 ${_manifest_target_last})
            string(JSON _package_target GET "${_manifest_json}" targets ${_index})
            if(NOT TARGET "${_package_target}")
                message(FATAL_ERROR
                    "[Telos] Package '${NAME}' manifest declares target '${_package_target}', "
                    "but its CMake package did not define it.")
            endif()

            get_target_property(_aliased_target "${_package_target}" ALIASED_TARGET)
            if(_aliased_target)
                set(_package_imported_target "${_aliased_target}")
            else()
                set(_package_imported_target "${_package_target}")
            endif()

            get_target_property(_is_imported "${_package_imported_target}" IMPORTED)
            if(_is_imported)
                get_target_property(_is_global "${_package_imported_target}" IMPORTED_GLOBAL)
                if(NOT _is_global)
                    set_property(TARGET "${_package_imported_target}"
                        PROPERTY IMPORTED_GLOBAL TRUE)
                endif()
            endif()
        endforeach()
    endif()

    list(APPEND _resolved_package_prefixes "${_extract_dir}")
    list(REMOVE_DUPLICATES _resolved_package_prefixes)
    set_property(GLOBAL PROPERTY TELOS_RESOLVED_PACKAGE_PREFIXES
        "${_resolved_package_prefixes}")
endfunction()

function(telos_resolve_dependency NAME)
    set(_one_value VERSION SOURCE_GIT_REPOSITORY SOURCE_GIT_TAG SOURCE_GIT_SHALLOW
        SOURCE_URL SOURCE_URL_SHA256 SOURCE_SUBDIR SOURCE_SETUP PACKAGE_BUNDLED_BY)
    set(_multi_value TARGETS SOURCE_OPTIONS SOURCE_GIT_SUBMODULES SOURCE_PATCH_COMMAND)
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

    if(_provider STREQUAL "PACKAGE")
        if(DEP_PACKAGE_BUNDLED_BY)
            set_property(GLOBAL APPEND PROPERTY TELOS_PENDING_BUNDLED_DEPENDENCIES "${NAME}")
            set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_TARGETS" "${DEP_TARGETS}")
            set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_BUNDLED_BY" "${DEP_PACKAGE_BUNDLED_BY}")
            set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_PROVIDER" PACKAGE)
            set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_VERSION" "${DEP_VERSION}")
            set_property(GLOBAL APPEND PROPERTY TELOS_RESOLVED_DEPENDENCIES "${NAME}")
            return()
        endif()

        _telos_resolve_prebuilt_dependency("${NAME}" "${DEP_VERSION}" "${DEP_TARGETS}")
    else()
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

            cmake_policy(SET CMP0097 NEW)
            if("SOURCE_GIT_SUBMODULES" IN_LIST DEP_KEYWORDS_MISSING_VALUES)
                set(_fetch_args
                    GIT_REPOSITORY "${DEP_SOURCE_GIT_REPOSITORY}"
                    GIT_TAG "${DEP_SOURCE_GIT_TAG}"
                    GIT_SHALLOW "${_git_shallow}")
                if(DEP_SOURCE_SUBDIR)
                    list(APPEND _fetch_args SOURCE_SUBDIR "${DEP_SOURCE_SUBDIR}")
                endif()
                if(DEP_SOURCE_PATCH_COMMAND)
                    list(APPEND _fetch_args PATCH_COMMAND ${DEP_SOURCE_PATCH_COMMAND})
                endif()
                # Keep this empty value as a literal FetchContent argument. A CMake
                # list cannot reliably preserve an empty element when expanded, and
                # omitting it makes Git recursively clone every upstream submodule.
                FetchContent_Declare("${NAME}" ${_fetch_args} GIT_SUBMODULES "")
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
                if(DEP_SOURCE_PATCH_COMMAND)
                    list(APPEND _fetch_args PATCH_COMMAND ${DEP_SOURCE_PATCH_COMMAND})
                endif()
                FetchContent_Declare("${NAME}" ${_fetch_args})
            endif()
        elseif(_has_url)
            set(_fetch_args
                URL "${DEP_SOURCE_URL}"
                URL_HASH "SHA256=${DEP_SOURCE_URL_SHA256}")
            if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
                list(APPEND _fetch_args DOWNLOAD_EXTRACT_TIMESTAMP ON)
            endif()
            if(DEP_SOURCE_SUBDIR)
                list(APPEND _fetch_args SOURCE_SUBDIR "${DEP_SOURCE_SUBDIR}")
            endif()
            if(DEP_SOURCE_PATCH_COMMAND)
                list(APPEND _fetch_args PATCH_COMMAND ${DEP_SOURCE_PATCH_COMMAND})
            endif()
            FetchContent_Declare("${NAME}" ${_fetch_args})
        endif()

        if(_has_git OR _has_url)
            cmake_policy(SET CMP0097 NEW)
            FetchContent_MakeAvailable("${NAME}")
            FetchContent_GetProperties("${NAME}" SOURCE_DIR _source_dir BINARY_DIR _binary_dir)
        else()
            set(_source_dir "")
            set(_binary_dir "")
        endif()

        if(DEP_SOURCE_SETUP)
            if(NOT DEP_SOURCE_SETUP MATCHES "^[A-Za-z_][A-Za-z0-9_]*$" OR
               NOT COMMAND "${DEP_SOURCE_SETUP}")
                message(FATAL_ERROR
                    "[Telos] SOURCE_SETUP '${DEP_SOURCE_SETUP}' for dependency '${NAME}' "
                    "must name a CMake function declared before telos_resolve_dependency().")
            endif()
            cmake_language(CALL "${DEP_SOURCE_SETUP}" "${NAME}" "${_source_dir}" "${_binary_dir}")
        endif()

        set("${NAME}_SOURCE_DIR" "${_source_dir}" PARENT_SCOPE)
        set("${NAME}_BINARY_DIR" "${_binary_dir}" PARENT_SCOPE)
    endif()

    foreach(_target IN LISTS DEP_TARGETS)
        if(NOT TARGET "${_target}")
            message(FATAL_ERROR
                "[Telos] ${_provider} provider for dependency '${NAME}' did not define target '${_target}'.")
        endif()
    endforeach()

    set_property(GLOBAL APPEND PROPERTY TELOS_RESOLVED_DEPENDENCIES "${NAME}")
    set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_PROVIDER" "${_provider}")
    set_property(GLOBAL PROPERTY "TELOS_DEPENDENCY_${NAME}_VERSION" "${DEP_VERSION}")
endfunction()

function(telos_validate_dependency_packages)
    get_property(_pending_dependencies GLOBAL PROPERTY TELOS_PENDING_BUNDLED_DEPENDENCIES)
    foreach(_dependency IN LISTS _pending_dependencies)
        get_property(_targets GLOBAL PROPERTY "TELOS_DEPENDENCY_${_dependency}_TARGETS")
        get_property(_bundle GLOBAL PROPERTY "TELOS_DEPENDENCY_${_dependency}_BUNDLED_BY")
        foreach(_target IN LISTS _targets)
            if(NOT TARGET "${_target}")
                message(FATAL_ERROR
                    "[Telos] Dependency '${_dependency}' is declared as part of package '${_bundle}', "
                    "but that package did not provide target '${_target}'.")
            endif()
        endforeach()
    endforeach()
endfunction()
