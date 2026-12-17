cmake_minimum_required(VERSION 3.24)
project(TelosDependencyPackageProducerFixture LANGUAGES CXX)

if(NOT DEFINED PACKAGE_MODE)
    message(FATAL_ERROR "PACKAGE_MODE must be PRODUCE or CONSUME.")
endif()

if(PACKAGE_MODE STREQUAL "PRODUCE")
    include("${CMAKE_CURRENT_LIST_DIR}/../../DependencyPackageProducer.cmake")

    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/include/fixture")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/include/fixture/api.hpp"
        "#pragma once\nint fixture_value();\n")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/fixture.cpp"
        "#include <fixture/api.hpp>\nint fixture_value() { return 42; }\n")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/tool.cpp" "int main() { return 0; }\n")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/runtime-companion.dat" "fixture-runtime-data\n")

    add_library(fixture_library STATIC "${CMAKE_CURRENT_BINARY_DIR}/fixture.cpp")
    target_include_directories(fixture_library PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
        "$<INSTALL_INTERFACE:include>"
    )
    add_executable(fixture_tool "${CMAKE_CURRENT_BINARY_DIR}/tool.cpp")

    telos_install_dependency_package(Fixture
        VERSION 1.0.0
        PACKAGE_CONFIG_NAME Fixture
        TARGETS fixture_library
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/include"
        ALIASES "fixture::library=fixture_library"
        RUNTIME_TARGETS fixture_tool
        RUNTIME_FILES "${CMAKE_CURRENT_BINARY_DIR}/runtime-companion.dat"
        COMPONENT FixturePackage
    )
elseif(PACKAGE_MODE STREQUAL "CONSUME")
    if(NOT PACKAGE_PREFIX)
        message(FATAL_ERROR "PACKAGE_PREFIX is required in CONSUME mode.")
    endif()
    list(PREPEND CMAKE_PREFIX_PATH "${PACKAGE_PREFIX}")
    find_package(Fixture CONFIG REQUIRED)

    if(NOT TARGET fixture_library OR NOT TARGET fixture::library)
        message(FATAL_ERROR "The package did not restore its exported target and alias.")
    endif()

    get_target_property(_include_dirs fixture_library INTERFACE_INCLUDE_DIRECTORIES)
    file(TO_CMAKE_PATH "${PACKAGE_PREFIX}/include" _expected_include_dir)
    string(FIND "${_include_dirs}" "${_expected_include_dir}" _include_dir_position)
    if(_include_dir_position EQUAL -1 OR
       NOT EXISTS "${_expected_include_dir}/fixture/api.hpp")
        message(FATAL_ERROR
            "The imported target does not resolve to the staged include tree. "
            "Expected '${_expected_include_dir}' in '${_include_dirs}'.")
    endif()

    if(NOT EXISTS "${PACKAGE_PREFIX}/bin/fixture_tool" AND
       NOT EXISTS "${PACKAGE_PREFIX}/bin/fixture_tool.exe")
        message(FATAL_ERROR "The runtime executable was not staged.")
    endif()
    if(NOT EXISTS "${PACKAGE_PREFIX}/bin/runtime-companion.dat")
        message(FATAL_ERROR "The runtime companion file was not staged.")
    endif()
else()
    message(FATAL_ERROR "Unknown PACKAGE_MODE '${PACKAGE_MODE}'.")
endif()
