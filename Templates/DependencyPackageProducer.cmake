include_guard(GLOBAL)

include(CMakeParseArguments)

# Stage a set of real build targets as a relocatable dependency package.
# TARGETS is the complete exported target closure. Public headers are staged
# from explicitly declared include directories; the helper never guesses API.
function(telos_install_dependency_package NAME)
    set(_options)
    set(_one_value VERSION NAMESPACE EXPORT_SET)
    set(_multi_value TARGETS INCLUDE_DIRECTORIES)
    cmake_parse_arguments(PKG "${_options}" "${_one_value}" "${_multi_value}" ${ARGN})

    if(PKG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "[Telos Package] Unknown package arguments: ${PKG_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT PKG_VERSION OR NOT PKG_TARGETS)
        message(FATAL_ERROR "[Telos Package] '${NAME}' requires VERSION and TARGETS.")
    endif()

    if(PKG_EXPORT_SET)
        set(_export_set "${PKG_EXPORT_SET}")
    else()
        string(MAKE_C_IDENTIFIER "${NAME}" _export_id)
        set(_export_set "TelosDependency_${_export_id}")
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

        target_include_directories("${_target}" INTERFACE "$<INSTALL_INTERFACE:include>")
        list(APPEND _exported_targets "${_target}")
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
            DESTINATION include
            COMPONENT Development
        )
    endforeach()

    list(REMOVE_DUPLICATES _exported_targets)
    install(TARGETS ${_exported_targets}
        EXPORT "${_export_set}"
        RUNTIME DESTINATION bin COMPONENT Runtime
        LIBRARY DESTINATION lib COMPONENT Runtime
        ARCHIVE DESTINATION lib COMPONENT Development
        INCLUDES DESTINATION include
    )

    set(_namespace "${PKG_NAMESPACE}")
    if(_namespace AND NOT _namespace MATCHES "::$")
        message(FATAL_ERROR "[Telos Package] NAMESPACE must be empty or end in '::'.")
    endif()
    install(EXPORT "${_export_set}"
        FILE TelosDependencyTargets.cmake
        NAMESPACE "${_namespace}"
        DESTINATION .
        COMPONENT Development
    )

    set(_config_file "${CMAKE_CURRENT_BINARY_DIR}/${_export_set}Dependency.cmake")
    file(WRITE "${_config_file}"
        "include(\\"${CMAKE_CURRENT_LIST_DIR}/TelosDependencyTargets.cmake\\")\\n")
    install(FILES "${_config_file}"
        DESTINATION .
        RENAME TelosDependency.cmake
        COMPONENT Development
    )

    set(_package_targets "")
    foreach(_target IN LISTS _exported_targets)
        get_target_property(_export_name "${_target}" EXPORT_NAME)
        if(NOT _export_name)
            set(_export_name "${_target}")
        endif()
        list(APPEND _package_targets "${_namespace}${_export_name}")
    endforeach()
    set_property(GLOBAL PROPERTY "TELOS_PACKAGE_${_export_id}_TARGETS" "${_package_targets}")
    set_property(GLOBAL PROPERTY "TELOS_PACKAGE_${_export_id}_VERSION" "${PKG_VERSION}")
endfunction()
