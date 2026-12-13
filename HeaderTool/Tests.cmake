# Build-tool-owned regression tests. The workspace includes this file for
# every discovered build tool in both normal (prebuilt) and developer modes.
telos_get_build_tool("${BUILD_TOOL_PROJECT_NAME}" BUILD_TOOL_TEST_COMMAND BUILD_TOOL_TEST_DEPENDENCIES BUILD_TOOL_TEST_STAGE)

add_test(
    NAME ReflectionHeaderToolDiscovery
    COMMAND ${CMAKE_COMMAND}
        "-DTOOL=${BUILD_TOOL_TEST_COMMAND}"
        "-DFIXTURE=${CMAKE_SOURCE_DIR}/Tests/Resources/HeaderTool/Fixtures/ReflectionFixture.h"
        "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/HeaderToolTests/ReflectionFixture.gen.cpp"
        -P ${CMAKE_SOURCE_DIR}/Tests/Resources/HeaderTool/VerifyReflectionHeaderTool.cmake
)

add_test(
    NAME ReflectionHeaderToolCrossModuleInterfaces
    COMMAND ${CMAKE_COMMAND}
        "-DTOOL=${BUILD_TOOL_TEST_COMMAND}"
        "-DFIXTURE_DIRECTORY=${CMAKE_SOURCE_DIR}/Tests/Resources/HeaderTool/Fixtures/CrossModule"
        "-DOUTPUT_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/HeaderToolTests/CrossModule"
        -P ${CMAKE_SOURCE_DIR}/Tests/Resources/HeaderTool/VerifyReflectionCrossModule.cmake
)
