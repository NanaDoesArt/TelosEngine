# ==============================================================================
# Project tool target template.
# Copied into <Project>/Tools/<Tool>/CMakeLists.txt on every configure.
# Never edit that copy: this file is the source of truth.
# ==============================================================================

get_filename_component(TOOL_NAME "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
include("${CMAKE_CURRENT_SOURCE_DIR}/Build.cmake")

if(NOT TOOL_SOURCE_FILES)
    message(FATAL_ERROR "[Telos] Tool '${PROJECT_NAME}/${TOOL_NAME}' has no TOOL_SOURCE_FILES.")
endif()

set(TOOL_TARGET_NAME "Tool_${PROJECT_NAME}_${TOOL_NAME}")
add_executable(${TOOL_TARGET_NAME} EXCLUDE_FROM_ALL ${TOOL_SOURCE_FILES})
target_compile_features(${TOOL_TARGET_NAME} PRIVATE cxx_std_20)

if(TOOL_SYSTEM_INCLUDE_DIRECTORIES)
    target_include_directories(${TOOL_TARGET_NAME} SYSTEM PRIVATE
        ${TOOL_SYSTEM_INCLUDE_DIRECTORIES})
endif()
if(TOOL_INCLUDE_DIRECTORIES)
    target_include_directories(${TOOL_TARGET_NAME} PRIVATE
        ${TOOL_INCLUDE_DIRECTORIES})
endif()
if(TOOL_COMPILE_OPTIONS)
    target_compile_options(${TOOL_TARGET_NAME} PRIVATE ${TOOL_COMPILE_OPTIONS})
endif()
if(TOOL_COMPILE_DEFINITIONS)
    target_compile_definitions(${TOOL_TARGET_NAME} PRIVATE ${TOOL_COMPILE_DEFINITIONS})
endif()
if(TOOL_THIRD_PARTY_DEPENDENCIES)
    target_link_libraries(${TOOL_TARGET_NAME} PRIVATE ${TOOL_THIRD_PARTY_DEPENDENCIES})
endif()

set_target_properties(${TOOL_TARGET_NAME} PROPERTIES
    FOLDER "Tools/${PROJECT_NAME}"
)
if(TOOL_BUILD_RPATH)
    set_property(TARGET ${TOOL_TARGET_NAME} APPEND PROPERTY BUILD_RPATH
        ${TOOL_BUILD_RPATH})
endif()

if(WIN32)
    add_custom_command(TARGET ${TOOL_TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:${TOOL_TARGET_NAME}>
            $<TARGET_FILE_DIR:${TOOL_TARGET_NAME}>
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
endif()

if(TOOL_ROLE STREQUAL "REFLECTION_HEADER_TOOL")
    set_property(GLOBAL PROPERTY TELOS_REFLECTION_HEADER_TOOL_TARGET
        "${TOOL_TARGET_NAME}")
endif()
