cmake_minimum_required(VERSION 3.21)

project(TelosReflectionHeaderTool LANGUAGES CXX)

find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)

add_executable(TelosReflectionHeaderTool
    "${CMAKE_CURRENT_SOURCE_DIR}/Tool/Main.cpp"
)

target_compile_features(TelosReflectionHeaderTool PRIVATE cxx_std_20)
target_include_directories(TelosReflectionHeaderTool SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
    ${CLANG_INCLUDE_DIRS}
)

separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_options(TelosReflectionHeaderTool PRIVATE ${LLVM_DEFINITIONS_LIST})

if(TARGET clang-cpp)
    target_link_libraries(TelosReflectionHeaderTool PRIVATE clang-cpp)
else()
    target_link_libraries(TelosReflectionHeaderTool PRIVATE
        clangTooling
        clangFrontend
        clangAST
        clangBasic
        clangLex
    )
endif()

set_property(TARGET TelosReflectionHeaderTool APPEND PROPERTY BUILD_RPATH
    ${LLVM_LIBRARY_DIRS}
    ${CLANG_LIBRARY_DIRS}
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
