cmake_minimum_required(VERSION 3.21)

project(TelosHeaderOnlyDependencyPackageConsumer LANGUAGES CXX)

foreach(_required RTM_PACKAGE_PREFIX THREAD_POOL_PACKAGE_PREFIX)
    if(NOT DEFINED ${_required} OR NOT IS_DIRECTORY "${${_required}}")
        message(FATAL_ERROR "${_required} must point to an installed dependency package prefix.")
    endif()
    if(NOT EXISTS "${${_required}}/TelosDependency.cmake")
        message(FATAL_ERROR "${_required} does not contain TelosDependency.cmake.")
    endif()
    if(NOT EXISTS "${${_required}}/TelosDependency.json")
        message(FATAL_ERROR "${_required} does not contain TelosDependency.json.")
    endif()
endforeach()

include("${RTM_PACKAGE_PREFIX}/TelosDependency.cmake")
include("${THREAD_POOL_PACKAGE_PREFIX}/TelosDependency.cmake")

foreach(_target RTM RTM::RTM BS_thread_pool Threads::Threads)
    if(NOT TARGET "${_target}")
        message(FATAL_ERROR "Installed header-only packages did not define required target '${_target}'.")
    endif()
endforeach()

add_executable(header_only_package_consumer main.cpp)
target_link_libraries(header_only_package_consumer PRIVATE RTM::RTM BS_thread_pool)
