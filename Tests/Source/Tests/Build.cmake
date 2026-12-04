# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "Default")

set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::RObject
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::Serialization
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
set(_TELOS_SAVED_TRY_COMPILE_TARGET_TYPE "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(_TELOS_COMPILE_TEST_FLAGS
    "-DCMAKE_CXX_STANDARD:STRING=20"
    "-DCMAKE_CXX_STANDARD_REQUIRED:BOOL=ON"
)

try_compile(
    TELOS_INCOMPLETE_SHARED_HANDLE_COMPILES
    "${CMAKE_CURRENT_BINARY_DIR}/CompileTests/IncompleteSharedHandle"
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
    "${CMAKE_CURRENT_BINARY_DIR}/CompileTests/RObjectSharedOwnership"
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
        "TSharedPtr cannot manage RObject subclasses")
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
