# This source folder contributes a host test executable, not a runtime module.
set(MODULE_KIND "BUILD_TOOL")

add_executable(${PARENT_PROJECT_NAME} EXCLUDE_FROM_ALL
    "${PRIVATE_DIR}/Main.cpp")
target_compile_features(${PARENT_PROJECT_NAME} PRIVATE cxx_std_20)

# The dependency list also stages runtime binaries beside the tool, but staging does
# not create link dependencies. The runner calls these module APIs directly.
target_link_libraries(${PARENT_PROJECT_NAME} PRIVATE ${BUILD_TOOL_DEPENDENCY_MODULES})

# TypeRegistration's module-sensitive templates need the same identity contract
# as an ordinary reflected module. The test host owns a permanent lease domain.
set(TEST_MODULE_NAME "${PARENT_PROJECT_NAME}_SerializationTests")
string(SHA256 TEST_MODULE_HASH "${TEST_MODULE_NAME}")
string(SUBSTRING "${TEST_MODULE_HASH}" 0 16 TEST_MODULE_HEX)
target_compile_definitions(${PARENT_PROJECT_NAME} PRIVATE
    TELOS_CURRENT_MODULE_NAME="${TEST_MODULE_NAME}"
    TELOS_CURRENT_MODULE_ID=0x${TEST_MODULE_HEX}ULL
    TELOS_CURRENT_MODULE_PATH_NAME="${PARENT_PROJECT_NAME}::SerializationTests"
)

add_custom_target(run-serialization-tests
    COMMAND $<TARGET_FILE:${PARENT_PROJECT_NAME}>
    DEPENDS ${PARENT_PROJECT_NAME}
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    VERBATIM
)
