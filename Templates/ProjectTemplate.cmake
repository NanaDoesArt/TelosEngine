get_filename_component(DIR_NAME "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
project(${DIR_NAME} LANGUAGES CXX)

# Target.cmake is the project descriptor. The workspace also reads it during
# discovery; reading it again here keeps the generated file usable on its own.
set(PROJECT_KIND "RUNTIME")
set(BUILD_STAGE "")
include("${CMAKE_CURRENT_SOURCE_DIR}/Target.cmake")
set(BUILD_TOOL_PROJECT FALSE)
if(PROJECT_KIND STREQUAL "BUILD_TOOL")
    set(BUILD_TOOL_PROJECT TRUE)
    if(NOT DEVELOPER_ONLY OR NOT BUILD_STAGE MATCHES "^[A-Z][A-Z0-9_]*$")
        message(FATAL_ERROR "[Telos] Build-tool project '${PROJECT_NAME}' must be DEVELOPER_ONLY and declare BUILD_STAGE.")
    endif()
elseif(NOT PROJECT_KIND STREQUAL "RUNTIME" AND NOT PROJECT_KIND STREQUAL "TEST")
    message(FATAL_ERROR "[Telos] Project '${PROJECT_NAME}' has unsupported PROJECT_KIND '${PROJECT_KIND}'. Use RUNTIME or TEST.")
endif()

# Dependencies belong to the project regardless of whether it produces runtime
# modules or an engine-internal build tool.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Dependencies.cmake")
    set(CMAKE_FOLDER "ThirdParty")
    include("${CMAKE_CURRENT_SOURCE_DIR}/Dependencies.cmake")
    unset(CMAKE_FOLDER)
endif()

# Every project uses the same Source/<Module>/Build.cmake discovery path.
# Build-tool projects expose executables rather than runtime modules.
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

# Only runtime modules enter the module graph. Build-tool source folders
# use the same discovery path, but create an executable instead.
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

# A build-tool project exposes one executable and is not packaged as a
# runtime project. Its output location is a workspace-wide distribution contract.
if(BUILD_TOOL_PROJECT)
    if(CURRENT_PROJECT_RUNTIME_MODULES)
        message(FATAL_ERROR "[Telos] Build-tool project '${DIR_NAME}' may contain build-tool source folders only.")
    endif()
    if(NOT TARGET "${PROJECT_NAME}")
        message(FATAL_ERROR "[Telos] Build-tool project '${DIR_NAME}' did not define its project-named executable '${PROJECT_NAME}'.")
    endif()
    get_target_property(BUILD_TOOL_TYPE "${PROJECT_NAME}" TYPE)
    if(NOT BUILD_TOOL_TYPE STREQUAL "EXECUTABLE")
        message(FATAL_ERROR "[Telos] Build-tool target '${PROJECT_NAME}' must be an executable.")
    endif()

    set(TELOS_BUILD_TOOLS_DIR
        "${CMAKE_SOURCE_DIR}/BuildTools/${CMAKE_HOST_SYSTEM_NAME}-${CMAKE_HOST_SYSTEM_PROCESSOR}")
    file(MAKE_DIRECTORY "${TELOS_BUILD_TOOLS_DIR}")
    set_target_properties("${PROJECT_NAME}" PROPERTIES
        FOLDER "BuildTools"
        RUNTIME_OUTPUT_DIRECTORY "${TELOS_BUILD_TOOLS_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${TELOS_BUILD_TOOLS_DIR}"
    )
    foreach(CONFIGURATION DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
        if(CONFIGURATION STREQUAL "RELEASE")
            set(CONFIGURATION_OUTPUT_DIR "${TELOS_BUILD_TOOLS_DIR}")
        else()
            set(CONFIGURATION_OUTPUT_DIR "${TELOS_BUILD_TOOLS_DIR}/${CONFIGURATION}")
        endif()
        set_target_properties("${PROJECT_NAME}" PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY_${CONFIGURATION} "${CONFIGURATION_OUTPUT_DIR}"
            LIBRARY_OUTPUT_DIRECTORY_${CONFIGURATION} "${CONFIGURATION_OUTPUT_DIR}"
        )
    endforeach()
    set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${PROJECT_NAME}_TARGET" "${PROJECT_NAME}")
    set_property(GLOBAL PROPERTY "TELOS_BUILD_TOOL_${PROJECT_NAME}_STAGE" "${BUILD_STAGE}")
endif()

# The project/package target is created once by telos_package_project().
# Avoid a second Project_<Name> aggregate target in IDE build-target selectors.
