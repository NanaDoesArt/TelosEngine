cmake_minimum_required(VERSION 3.21)

# Create the immutable archive consumed by telos_resolve_dependency().
# PACKAGE_ROOT is a staged install prefix containing TelosDependency.cmake
# and all files referenced by that target configuration.
foreach(_required NAME VERSION PLATFORM ARCHITECTURE CONFIGURATION COMPILER_ABI TARGETS PACKAGE_ROOT OUTPUT)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "[Telos Package] Missing required -D${_required}=... argument.")
    endif()
endforeach()

if(NOT IS_DIRECTORY "${PACKAGE_ROOT}")
    message(FATAL_ERROR "[Telos Package] Package root does not exist: ${PACKAGE_ROOT}")
endif()
if(NOT EXISTS "${PACKAGE_ROOT}/TelosDependency.cmake")
    message(FATAL_ERROR "[Telos Package] Package root must contain TelosDependency.cmake.")
endif()
if(NOT CONFIGURATION MATCHES "^(Release|Debug|RelWithDebInfo|Any)$")
    message(FATAL_ERROR "[Telos Package] Unsupported configuration '${CONFIGURATION}'.")
endif()
if(NOT TARGETS)
    message(FATAL_ERROR "[Telos Package] At least one public target must be declared.")
endif()

# These values are emitted as JSON strings. Reject characters that would
# require JSON escaping instead of silently creating an invalid manifest.
foreach(_field NAME VERSION PLATFORM ARCHITECTURE CONFIGURATION COMPILER_ABI)
    if("${${_field}}" MATCHES "[\r\n\"\\]")
        message(FATAL_ERROR "[Telos Package] ${_field} contains an unsupported control or escape character.")
    endif()
endforeach()

set(_manifest "{}")
string(JSON _manifest SET "${_manifest}" schema_version 1)
foreach(_field name version platform architecture configuration compiler_abi)
    string(TOUPPER "${_field}" _input)
    string(JSON _manifest SET "${_manifest}" "${_field}" "\"\${${_input}}\"")
endforeach()

set(_target_array "[]")
set(_target_index 0)
set(_seen_targets "")
foreach(_target IN LISTS TARGETS)
    if("${_target}" STREQUAL "" OR "${_target}" MATCHES "[\r\n\"\\]")
        message(FATAL_ERROR "[Telos Package] TARGETS contains an empty or unsupported target name.")
    endif()
    if(_target IN_LIST _seen_targets)
        message(FATAL_ERROR "[Telos Package] Target '${_target}' is declared more than once.")
    endif()
    list(APPEND _seen_targets "${_target}")
    string(JSON _target_array SET "${_target_array}" ${_target_index} "\"\${_target}\"")
    math(EXPR _target_index "${_target_index} + 1")
endforeach()
string(JSON _manifest SET "${_manifest}" targets "${_target_array}")
file(WRITE "${PACKAGE_ROOT}/TelosDependency.json" "${_manifest}\n")

get_filename_component(_output_dir "${OUTPUT}" DIRECTORY)
if(_output_dir)
    file(MAKE_DIRECTORY "${_output_dir}")
endif()
file(REMOVE "${OUTPUT}" "${OUTPUT}.sha256")
file(ARCHIVE_CREATE
    OUTPUT "${OUTPUT}"
    PATHS "${PACKAGE_ROOT}/."
    BASE_DIRECTORY "${PACKAGE_ROOT}"
    FORMAT zip
)
file(SHA256 "${OUTPUT}" _archive_hash)
file(WRITE "${OUTPUT}.sha256" "${_archive_hash}\n")
message(STATUS "[Telos Package] Created ${OUTPUT}")
message(STATUS "[Telos Package] SHA-256: ${_archive_hash}")
