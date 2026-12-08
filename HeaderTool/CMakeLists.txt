cmake_minimum_required(VERSION 3.21)

project(TelosReflectionHeaderTool LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/ReflectionHeaderTool.cmake")
telos_add_reflection_header_tool(
    TelosReflectionHeaderTool
    "${CMAKE_CURRENT_SOURCE_DIR}/Tool/Main.cpp"
)

include(CTest)
if(BUILD_TESTING)
    add_test(
        NAME ReflectionHeaderToolDiscovery
        COMMAND ${CMAKE_COMMAND}
            -DTOOL=$<TARGET_FILE:TelosReflectionHeaderTool>
            -DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures/ReflectionFixture.h
            -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/Tests/ReflectionFixture.gen.cpp
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/VerifyReflectionHeaderTool.cmake
    )
endif()
