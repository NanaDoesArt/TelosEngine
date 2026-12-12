get_filename_component(DIR_NAME "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
project(${DIR_NAME} LANGUAGES CXX)

# Target.cmake is the project descriptor. The workspace also reads it during
# discovery; reading it again here keeps the generated file usable on its own.
set(PROJECT_KIND "RUNTIME")
include("${CMAKE_CURRENT_SOURCE_DIR}/Target.cmake")
set(HOST_TOOL_TARGET "")
if(PROJECT_KIND STREQUAL "HOST_TOOL")
    set(HOST_TOOL_TARGET "${PROJECT_NAME}")
endif()

# Dependencies belong to the project regardless of whether it produces runtime
# modules or a host-side tool.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Dependencies.cmake")
    set(CMAKE_FOLDER "ThirdParty")
    include("${CMAKE_CURRENT_SOURCE_DIR}/Dependencies.cmake")
    unset(CMAKE_FOLDER)
endif()

# Every project uses the same Source/<Module>/Build.cmake discovery path.
# Host-tool projects expose executables rather than runtime modules.
set(SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Source")
file(GLOB CHILDFOLDERS RELATIVE "${SOURCE_DIR}" CONFIGURE_DEPENDS "${SOURCE_DIR}/*")

set(CURRENT_PROJECT_MODULES "")
foreach(FOLDER ${CHILDFOLDERS})
    set(MOD_DIR "${SOURCE_DIR}/${FOLDER}")
    if(NOT IS_DIRECTORY "${MOD_DIR}" OR NOT EXISTS "${MOD_DIR}/Build.cmake")
        continue()
    endif()

    list(APPEND CURRENT_PROJECT_MODULES ${FOLDER})
    configure_file("${CMAKE_SOURCE_DIR}/Templates/ModuleTemplate.cmake" "${MOD_DIR}/CMakeLists.txt" COPYONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MOD_DIR}/CMakeLists.txt")
endforeach()

foreach(MODULE ${CURRENT_PROJECT_MODULES})
    set(PARENT_PROJECT_NAME ${PROJECT_NAME})
    add_subdirectory("Source/${MODULE}")
endforeach()

# Only runtime modules enter the module graph. Host-tool source folders
# still use normal discovery, but their Build.cmake creates a host executable.
set(CURRENT_PROJECT_RUNTIME_MODULES "")
foreach(MODULE IN LISTS CURRENT_PROJECT_MODULES)
    set(MODULE_TARGET "Module_${PROJECT_NAME}_${MODULE}")
    get_property(IS_RUNTIME_MODULE GLOBAL PROPERTY "${MODULE_TARGET}_IS_RUNTIME_MODULE")
    if(IS_RUNTIME_MODULE)
        list(APPEND CURRENT_PROJECT_RUNTIME_MODULES "${MODULE}")
    endif()
endforeach()

set(PREFIXED_MODULES "")
foreach(MODULE IN LISTS CURRENT_PROJECT_RUNTIME_MODULES)
    list(APPEND PREFIXED_MODULES "Module_${PROJECT_NAME}_${MODULE}")
endforeach()

set_property(GLOBAL PROPERTY "${PROJECT_NAME}_COMPILED_MODULES" "${PREFIXED_MODULES}")
set_property(GLOBAL APPEND PROPERTY "ALL_COMPILED_MODULES" "${PREFIXED_MODULES}")

# A host-tool project exposes one declared executable. Its source folders
# are configured normally, but it is excluded from runtime packaging and boot.
if(HOST_TOOL_TARGET)
    if(NOT TARGET "${HOST_TOOL_TARGET}")
        message(FATAL_ERROR "[Telos] Host-tool project '${DIR_NAME}' did not define HOST_TOOL_TARGET '${HOST_TOOL_TARGET}'.")
    endif()
    get_target_property(HOST_TOOL_TYPE "${HOST_TOOL_TARGET}" TYPE)
    if(NOT HOST_TOOL_TYPE STREQUAL "EXECUTABLE")
        message(FATAL_ERROR "[Telos] HOST_TOOL_TARGET '${HOST_TOOL_TARGET}' in '${DIR_NAME}' must be an executable.")
    endif()
    if(CURRENT_PROJECT_RUNTIME_MODULES)
        message(FATAL_ERROR "[Telos] Host-tool project '${DIR_NAME}' may contain host-tool source folders only.")
    endif()
    set_target_properties("${HOST_TOOL_TARGET}" PROPERTIES FOLDER "BuildTools")
endif()

# The project/package target is created once by telos_package_project().
# Avoid a second Project_<Name> aggregate target in IDE build-target selectors.
