# ==============================================================================
# Copied into <Project>/CMakeLists.txt on every configure when the project's
# Target.cmake sets PREBUILD_STEP ON.
#
# Pre-build projects are host-side tools. They own their dependencies (for
# example LLVM/Clang) and a single executable target named by
# PREBUILD_EXECUTABLE. Unlike runtime projects they have no modules, no boot
# graph entry, and no package staging.
# ==============================================================================

if(NOT PREBUILD_EXECUTABLE)
    message(FATAL_ERROR
        "[Telos] Pre-build project '${DIR_NAME}' must set PREBUILD_EXECUTABLE "
        "in its Target.cmake.")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Dependencies.cmake")
    set(CMAKE_FOLDER "ThirdParty")
    include("${CMAKE_CURRENT_SOURCE_DIR}/Dependencies.cmake")
    unset(CMAKE_FOLDER)
endif()

# A pre-build project may keep host-tool targets in Tool/. The subdirectory is
# optional so a project can define its targets from Dependencies.cmake instead.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Tool/CMakeLists.txt")
    add_subdirectory(Tool)
endif()

if(NOT TARGET "${PREBUILD_EXECUTABLE}")
    message(FATAL_ERROR
        "[Telos] Pre-build project '${DIR_NAME}' did not define the "
        "'${PREBUILD_EXECUTABLE}' target.")
endif()

set_property(GLOBAL PROPERTY TELOS_PREBUILD_PROJECT "${DIR_NAME}")
set_property(GLOBAL PROPERTY TELOS_PREBUILD_EXECUTABLE_TARGET "${PREBUILD_EXECUTABLE}")

set(UNIQUE_PROJECT_NAME "Project_${DIR_NAME}")
add_custom_target(${UNIQUE_PROJECT_NAME})
add_dependencies(${UNIQUE_PROJECT_NAME} "${PREBUILD_EXECUTABLE}")
set_target_properties(${UNIQUE_PROJECT_NAME} PROPERTIES FOLDER "PreBuild")
