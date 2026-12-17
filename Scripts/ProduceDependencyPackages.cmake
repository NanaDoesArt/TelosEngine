cmake_minimum_required(VERSION 3.21)

# Install each declared dependency package for Release and Debug, then archive
# the relocatable install prefixes. Package descriptors are emitted by the
# generic dependency package producer during project configuration.
foreach(_required BUILD_DIR STAGING_DIR OUTPUT_DIR SOURCE_ROOT)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "Missing -D${_required}=... argument.")
    endif()
endforeach()

set(_metadata "${BUILD_DIR}/_telos/DependencyPackageToolchain.cmake")
set(_descriptor_dir "${BUILD_DIR}/_telos/dependency-package-descriptors")
if(NOT EXISTS "${_metadata}" OR NOT IS_DIRECTORY "${_descriptor_dir}")
    message(FATAL_ERROR "Dependency package descriptors/toolchain metadata are missing. Configure with TELOS_BUILD_DEPENDENCY_PACKAGES=ON.")
endif()
include("${_metadata}")

find_program(_cmake_command NAMES cmake REQUIRED)
file(MAKE_DIRECTORY "${STAGING_DIR}" "${OUTPUT_DIR}")
file(GLOB _descriptors "${_descriptor_dir}/*.cmake")
if(NOT _descriptors)
    message(FATAL_ERROR "No dependency package descriptors were generated.")
endif()

foreach(_descriptor IN LISTS _descriptors)
    include("${_descriptor}")
    set(_package_prefix "${STAGING_DIR}/${TELOS_PACKAGE_ID}")
    file(REMOVE_RECURSE "${_package_prefix}")
    file(MAKE_DIRECTORY "${_package_prefix}")

    foreach(_configuration Release Debug)
        execute_process(
            COMMAND "${_cmake_command}" --install "${BUILD_DIR}"
                --component "${TELOS_PACKAGE_COMPONENT}"
                --prefix "${_package_prefix}"
                --config "${_configuration}"
            RESULT_VARIABLE _install_result
            OUTPUT_VARIABLE _install_output
            ERROR_VARIABLE _install_error
        )
        if(NOT _install_result EQUAL 0)
            message(FATAL_ERROR
                "Could not stage ${TELOS_PACKAGE_NAME} (${_configuration}):\n"
                "${_install_output}\n${_install_error}")
        endif()
    endforeach()

    if(TELOS_PACKAGE_PORTABLE)
        set(_platform Any)
        set(_architecture Any)
        set(_compiler_abi Any)
    else()
        set(_platform "${TELOS_PACKAGE_PLATFORM}")
        set(_architecture "${TELOS_PACKAGE_ARCHITECTURE}")
        set(_compiler_abi "${TELOS_PACKAGE_COMPILER_ABI}")
    endif()

    set(_archive_name
        "${TELOS_PACKAGE_NAME}-${TELOS_PACKAGE_VERSION}-${_platform}-${_architecture}-${_compiler_abi}-Any.zip")
    set(_archive "${OUTPUT_DIR}/${_archive_name}")
    execute_process(
        COMMAND "${_cmake_command}"
            "-DNAME=${TELOS_PACKAGE_NAME}"
            "-DVERSION=${TELOS_PACKAGE_VERSION}"
            "-DPLATFORM=${_platform}"
            "-DARCHITECTURE=${_architecture}"
            "-DCONFIGURATION=Any"
            "-DCOMPILER_ABI=${_compiler_abi}"
            "-DTARGETS=${TELOS_PACKAGE_TARGETS}"
            "-DPACKAGE_ROOT=${_package_prefix}"
            "-DOUTPUT=${_archive}"
            -P "${SOURCE_ROOT}/Templates/PackageDependency.cmake"
        RESULT_VARIABLE _archive_result
        OUTPUT_VARIABLE _archive_output
        ERROR_VARIABLE _archive_error
    )
    if(NOT _archive_result EQUAL 0)
        message(FATAL_ERROR
            "Could not archive ${TELOS_PACKAGE_NAME}:\n${_archive_output}\n${_archive_error}")
    endif()
    message(STATUS "[Telos Package] Produced ${_archive}")
endforeach()
