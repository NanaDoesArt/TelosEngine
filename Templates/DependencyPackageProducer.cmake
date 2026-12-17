include_guard(GLOBAL)

include(CMakeParseArguments)

# Stage a set of real build targets as a relocatable dependency package.
# TARGETS is the complete exported target closure. Public headers are staged
# from explicitly declared include directories; the helper never guesses API.
function(telos_install_dependency_package NAME)
    set(_options PORTABLE)
    set(_one_value VERSION NAMESPACE EXPORT_SET COMPONENT INCLUDE_DESTINATION PACKAGE_CONFIG_NAME)
    set(_multi_value TARGETS INCLUDE_DIRECTORIES ALIASES RUNTIME_TARGETS RUNTIME_FILES FIND_DEPENDENCIES FIND_CONFIG_DEPENDENCIES)
    cmake_parse_arguments(PKG "${_options}" "${_one_value}" "${_multi_value}" ${ARGN})

    if(PKG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "[Telos Package] Unknown package arguments: ${PKG_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT PKG_VERSION OR NOT PKG_TARGETS)
        message(FATAL_ERROR "[Telos Package] '${NAME}' requires VERSION and TARGETS.")
    endif()

    string(MAKE_C_IDENTIFIER "${NAME}" _export_id)
    if(PKG_EXPORT_SET)
        set(_export_set "${PKG_EXPORT_SET}")
    else()
        set(_export_set "TelosDependency_${_export_id}")
    endif()

    if(PKG_COMPONENT)
        set(_package_component "${PKG_COMPONENT}")
    else()
        set(_package_component "TelosPackage_${_export_id}")
    endif()

    if(NOT _package_component MATCHES "^[A-Za-z0-9_.+-]+$")
        message(FATAL_ERROR "[Telos Package] COMPONENT must be a portable CMake component identifier.")
    endif()

    if(PKG_INCLUDE_DESTINATION)
        set(_include_destination "${PKG_INCLUDE_DESTINATION}")
    else()
        set(_include_destination "include")
    endif()
    if(IS_ABSOLUTE "${_include_destination}" OR
       "${_include_destination}" MATCHES "(^|/)\.\.(/|$)" OR
       NOT "${_include_destination}" MATCHES "^[A-Za-z0-9_.+-]+(/[A-Za-z0-9_.+-]+)*$")
        message(FATAL_ERROR
            "[Telos Package] INCLUDE_DESTINATION must be a safe relative package path.")
    endif()

    if(PKG_PACKAGE_CONFIG_NAME AND
       NOT PKG_PACKAGE_CONFIG_NAME MATCHES "^[A-Za-z][A-Za-z0-9_+-]*$")
        message(FATAL_ERROR
            "[Telos Package] PACKAGE_CONFIG_NAME must be a portable package identifier.")
    endif()

    set(_exported_targets "")
    foreach(_target IN LISTS PKG_TARGETS)
        if(NOT TARGET "${_target}")
            message(FATAL_ERROR "[Telos Package] '${NAME}' cannot export missing target '${_target}'.")
        endif()
        get_target_property(_aliased "${_target}" ALIASED_TARGET)
        if(_aliased)
            message(FATAL_ERROR "[Telos Package] '${_target}' is an alias. Export real target '${_aliased}' instead.")
        endif()
        get_target_property(_imported "${_target}" IMPORTED)
        if(_imported)
            message(FATAL_ERROR "[Telos Package] '${_target}' is imported and cannot be packaged as a source-built target.")
        endif()
        get_target_property(_target_type "${_target}" TYPE)
        if(_target_type STREQUAL "UTILITY")
            message(FATAL_ERROR "[Telos Package] Utility target '${_target}' is not distributable.")
        endif()

        list(APPEND _exported_targets "${_target}")
    endforeach()


    # Runtime tools are staged separately from the exported library closure.
    # Consumers may invoke these executables without linking them as targets.
    set(_runtime_targets "")
    foreach(_target IN LISTS PKG_RUNTIME_TARGETS)
        if(NOT TARGET "${_target}")
            message(FATAL_ERROR "[Telos Package] '${NAME}' cannot stage missing runtime target '${_target}'.")
        endif()
        get_target_property(_aliased "${_target}" ALIASED_TARGET)
        if(_aliased)
            message(FATAL_ERROR "[Telos Package] Runtime target '${_target}' is an alias. Stage real target '${_aliased}' instead.")
        endif()
        get_target_property(_imported "${_target}" IMPORTED)
        if(_imported)
            message(FATAL_ERROR "[Telos Package] Runtime target '${_target}' is imported and cannot be staged from this build.")
        endif()
        get_target_property(_target_type "${_target}" TYPE)
        if(NOT _target_type STREQUAL "EXECUTABLE")
            message(FATAL_ERROR "[Telos Package] Runtime target '${_target}' must be an executable; got '${_target_type}'.")
        endif()
        if(_target IN_LIST _exported_targets)
            message(FATAL_ERROR "[Telos Package] Runtime target '${_target}' cannot also be listed in TARGETS.")
        endif()
        list(APPEND _runtime_targets "${_target}")
    endforeach()
    if(_runtime_targets)
        list(REMOVE_DUPLICATES _runtime_targets)
        install(TARGETS ${_runtime_targets}
            RUNTIME DESTINATION bin
            COMPONENT "${_package_component}"
        )
    endif()

    set(_runtime_files "")
    foreach(_runtime_file IN LISTS PKG_RUNTIME_FILES)
        if(NOT IS_ABSOLUTE "${_runtime_file}")
            get_filename_component(_runtime_file "${_runtime_file}" ABSOLUTE
                BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        if(NOT EXISTS "${_runtime_file}" OR IS_DIRECTORY "${_runtime_file}")
            message(FATAL_ERROR "[Telos Package] Runtime file for '${NAME}' does not exist or is not a file: ${_runtime_file}")
        endif()
        if(_runtime_file IN_LIST _runtime_files)
            continue()
        endif()
        list(APPEND _runtime_files "${_runtime_file}")
        install(FILES "${_runtime_file}"
            DESTINATION bin
            COMPONENT "${_package_component}"
        )
    endforeach()

    set(_installed_include_dirs "")
    foreach(_include_dir IN LISTS PKG_INCLUDE_DIRECTORIES)
        if(NOT IS_ABSOLUTE "${_include_dir}")
            get_filename_component(_include_dir "${_include_dir}" ABSOLUTE
                BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        if(NOT IS_DIRECTORY "${_include_dir}")
            message(FATAL_ERROR "[Telos Package] Public include directory for '${NAME}' does not exist: ${_include_dir}")
        endif()
        if(_include_dir IN_LIST _installed_include_dirs)
            continue()
        endif()
        list(APPEND _installed_include_dirs "${_include_dir}")
        install(DIRECTORY "${_include_dir}/"
            DESTINATION "${_include_destination}"
            COMPONENT "${_package_component}"
        )
    endforeach()

    list(REMOVE_DUPLICATES _exported_targets)
    install(TARGETS ${_exported_targets}
        EXPORT "${_export_set}"
        RUNTIME DESTINATION "bin/$<CONFIG>" COMPONENT "${_package_component}"
        LIBRARY DESTINATION "lib/$<CONFIG>" COMPONENT "${_package_component}"
        ARCHIVE DESTINATION "lib/$<CONFIG>" COMPONENT "${_package_component}"
        INCLUDES DESTINATION "${_include_destination}"
    )

    set(_namespace "${PKG_NAMESPACE}")
    if(_namespace AND NOT _namespace MATCHES "::$")
        message(FATAL_ERROR "[Telos Package] NAMESPACE must be empty or end in '::'.")
    endif()
    set(_targets_install_dir "lib/cmake/${_export_id}")
    install(EXPORT "${_export_set}"
        FILE TelosDependencyTargets.cmake
        NAMESPACE "${_namespace}"
        DESTINATION "${_targets_install_dir}"
        COMPONENT "${_package_component}"
    )
    set(_config_content "")
    foreach(_dependency IN LISTS PKG_FIND_DEPENDENCIES)
        if(NOT _dependency MATCHES "^[A-Za-z][A-Za-z0-9_+-]*$")
            message(FATAL_ERROR "[Telos Package] Invalid find_package dependency '${_dependency}'.")
        endif()
        string(APPEND _config_content "find_package(${_dependency} REQUIRED)\n")
    endforeach()
    foreach(_dependency IN LISTS PKG_FIND_CONFIG_DEPENDENCIES)
        if(NOT _dependency MATCHES "^[A-Za-z][A-Za-z0-9_+-]*$")
            message(FATAL_ERROR "[Telos Package] Invalid CONFIG find_package dependency '${_dependency}'.")
        endif()
        string(APPEND _config_content "find_package(${_dependency} CONFIG REQUIRED)\n")
    endforeach()
    string(APPEND _config_content
        "include(\"\${CMAKE_CURRENT_LIST_DIR}/${_targets_install_dir}/TelosDependencyTargets.cmake\")\n")

    # Promote the exported imported targets before creating aliases. CMake
    # determines an imported alias's visibility when the alias is created, so
    # promoting targets only after loading this package is too late for aliases
    # consumed from sibling project directories.
    foreach(_target IN LISTS _exported_targets)
        get_target_property(_export_name "${_target}" EXPORT_NAME)
        if(NOT _export_name)
            set(_export_name "${_target}")
        endif()
        string(APPEND _config_content
            "set_property(TARGET ${_namespace}${_export_name} PROPERTY IMPORTED_GLOBAL TRUE)\n")
    endforeach()

    set(_package_targets "")
    foreach(_target IN LISTS _exported_targets)
        get_target_property(_export_name "${_target}" EXPORT_NAME)
        if(NOT _export_name)
            set(_export_name "${_target}")
        endif()
        list(APPEND _package_targets "${_namespace}${_export_name}")
    endforeach()

    foreach(_alias_declaration IN LISTS PKG_ALIASES)
        if(NOT _alias_declaration MATCHES "^([^=]+)=([^=]+)$")
            message(FATAL_ERROR "[Telos Package] Invalid ALIASES entry '${_alias_declaration}'; expected Alias::Name=real_target.")
        endif()
        set(_alias "${CMAKE_MATCH_1}")
        set(_real_target "${CMAKE_MATCH_2}")
        if(NOT _alias MATCHES "^[A-Za-z0-9_.+-]+(::[A-Za-z0-9_.+-]+)+$")
            message(FATAL_ERROR "[Telos Package] Invalid imported target alias '${_alias}'.")
        endif()
        if(NOT _real_target IN_LIST _exported_targets)
            message(FATAL_ERROR "[Telos Package] Alias '${_alias}' refers to '${_real_target}', which is not in TARGETS.")
        endif()
        get_target_property(_real_export_name "${_real_target}" EXPORT_NAME)
        if(NOT _real_export_name)
            set(_real_export_name "${_real_target}")
        endif()
        string(APPEND _config_content
            "if(NOT TARGET ${_alias})\n  add_library(${_alias} ALIAS ${_namespace}${_real_export_name})\nendif()\n")
        list(APPEND _package_targets "${_alias}")
    endforeach()

    set(_config_file "${CMAKE_CURRENT_BINARY_DIR}/${_export_set}Dependency.cmake")
    file(WRITE "${_config_file}" "${_config_content}")
    install(FILES "${_config_file}"
        DESTINATION .
        RENAME TelosDependency.cmake
        COMPONENT "${_package_component}"
    )
    if(PKG_PACKAGE_CONFIG_NAME)
        set(_package_config_dir "lib/cmake/${PKG_PACKAGE_CONFIG_NAME}")
        set(_package_config_file
            "${CMAKE_CURRENT_BINARY_DIR}/${_export_set}${PKG_PACKAGE_CONFIG_NAME}Config.cmake")
        file(WRITE "${_package_config_file}"
            "include(\"\${CMAKE_CURRENT_LIST_DIR}/../../../TelosDependency.cmake\")\n")
        install(FILES "${_package_config_file}"
            DESTINATION "${_package_config_dir}"
            RENAME "${PKG_PACKAGE_CONFIG_NAME}Config.cmake"
            COMPONENT "${_package_component}"
        )
    endif()
    list(REMOVE_DUPLICATES _package_targets)
    set_property(GLOBAL PROPERTY "TELOS_PACKAGE_${_export_id}_TARGETS" "${_package_targets}")
    set_property(GLOBAL PROPERTY "TELOS_PACKAGE_${_export_id}_VERSION" "${PKG_VERSION}")
    set_property(GLOBAL PROPERTY "TELOS_PACKAGE_${_export_id}_COMPONENT" "${_package_component}")

    # Persist the package recipe's generated contract for the post-build
    # archiver. The descriptor contains no host paths or build artifacts.
    set(_descriptor_dir "${CMAKE_BINARY_DIR}/_telos/dependency-package-descriptors")
    file(MAKE_DIRECTORY "${_descriptor_dir}")
    if(PKG_PORTABLE)
        set(_package_portable ON)
    else()
        set(_package_portable OFF)
    endif()
    file(WRITE "${_descriptor_dir}/${_export_id}.cmake"
        "set(TELOS_PACKAGE_ID [==[${_export_id}]==])\n"
        "set(TELOS_PACKAGE_NAME [==[${NAME}]==])\n"
        "set(TELOS_PACKAGE_VERSION [==[${PKG_VERSION}]==])\n"
        "set(TELOS_PACKAGE_COMPONENT [==[${_package_component}]==])\n"
        "set(TELOS_PACKAGE_TARGETS [==[${_package_targets}]==])\n"
        "set(TELOS_PACKAGE_PORTABLE [==[${_package_portable}]==])\n")
endfunction()
