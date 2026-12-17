cmake_minimum_required(VERSION 3.21)

include("${CMAKE_CURRENT_LIST_DIR}/../Templates/Dependencies.cmake")

function(assert_compiler_abi_compatibility EXPECTED PACKAGE_ABI REQUESTED_ABI)
    _telos_dependency_compiler_abis_compatible(
        "${PACKAGE_ABI}" "${REQUESTED_ABI}" ACTUAL)
    if(NOT "${ACTUAL}" STREQUAL "${EXPECTED}")
        message(FATAL_ERROR
            "Compiler ABI compatibility mismatch: package='${PACKAGE_ABI}', "
            "consumer='${REQUESTED_ABI}', expected=${EXPECTED}, actual=${ACTUAL}")
    endif()
endfunction()

# MSVC 19.44 servicing builds share the same _MSC_VER/toolset ABI family.
assert_compiler_abi_compatibility(TRUE "MSVC-19.44.35230.0" "MSVC-19.44.35229.0")
assert_compiler_abi_compatibility(TRUE "MSVC-19.44.35229.0" "MSVC-19.44.35230.0")

# Different MSVC minor toolsets and other compiler families remain distinct.
assert_compiler_abi_compatibility(FALSE "MSVC-19.43.35230.0" "MSVC-19.44.35229.0")
assert_compiler_abi_compatibility(FALSE "MSVC-19.44.35230.0" "GNU-13.3.0")
assert_compiler_abi_compatibility(FALSE "GNU-13.3.0" "GNU-13.3.1")
assert_compiler_abi_compatibility(TRUE "GNU-13.3.0" "GNU-13.3.0")

# Portable packages remain compiler-independent.
assert_compiler_abi_compatibility(TRUE "Any" "MSVC-19.44.35229.0")

message(STATUS "[Telos] Dependency compiler ABI compatibility checks passed.")
