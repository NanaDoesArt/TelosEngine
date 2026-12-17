cmake_minimum_required(VERSION 3.21)
project(TelosCompileContractTests LANGUAGES CXX)

if(NOT DEFINED TELOS_SOURCE_ROOT OR NOT DEFINED TELOS_COMPILE_TARGETS_FILE)
    message(FATAL_ERROR "The compile-contract test requires the engine root and target interface file.")
endif()
if(NOT EXISTS "${TELOS_COMPILE_TARGETS_FILE}")
    message(FATAL_ERROR "Compile probe target interface file does not exist: ${TELOS_COMPILE_TARGETS_FILE}")
endif()

# CMAKE_PROJECT_INCLUDE imports the flattened Core/RObject API targets into
# this project and each try_compile subproject.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
if(TELOS_CONFIGURATION)
    set(CMAKE_TRY_COMPILE_CONFIGURATION "${TELOS_CONFIGURATION}")
endif()

set(_try_compile_flags
    "-DCMAKE_CXX_STANDARD:STRING=20"
    "-DCMAKE_CXX_STANDARD_REQUIRED:BOOL=ON"
    "-DCMAKE_PROJECT_INCLUDE:FILEPATH=${TELOS_COMPILE_TARGETS_FILE}"
    "-DCMAKE_POLICY_VERSION_MINIMUM:STRING=3.10"
)

try_compile(
    _incomplete_handle_compiles
    "${CMAKE_CURRENT_BINARY_DIR}/i"
    SOURCES "${TELOS_SOURCE_ROOT}/Tests/Source/Tests/CompileTests/IncompleteSharedHandle.cpp"
    LINK_LIBRARIES Engine::CoreAPI
    CMAKE_FLAGS ${_try_compile_flags}
    OUTPUT_VARIABLE _incomplete_handle_output
)
if(NOT _incomplete_handle_compiles)
    message(FATAL_ERROR
        "[Telos Tests] TSharedPtr must support an incomplete, non-owning handle.\\n"
        "${_incomplete_handle_output}")
endif()

try_compile(
    _robject_ownership_compiles
    "${CMAKE_CURRENT_BINARY_DIR}/r"
    SOURCES "${TELOS_SOURCE_ROOT}/Tests/Source/Tests/CompileTests/RObjectSharedOwnershipRejected.cpp"
    LINK_LIBRARIES Engine::CoreAPI Engine::RObjectAPI
    CMAKE_FLAGS ${_try_compile_flags}
    OUTPUT_VARIABLE _robject_ownership_output
)
if(_robject_ownership_compiles)
    message(FATAL_ERROR
        "[Telos Tests] TSharedPtr unexpectedly accepted ownership of an RObject subclass.")
endif()
if(NOT _robject_ownership_output MATCHES "RObject subclasses cannot use MakeShared")
    message(FATAL_ERROR
        "[Telos Tests] RObject ownership probe failed for an unexpected reason.\\n"
        "${_robject_ownership_output}")
endif()

message(STATUS "[Telos Tests] Compile-contract checks passed.")
