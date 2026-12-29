# Shared Target.cmake contract for runtime projects and build tools.
#
# PROJECT_KIND selects the project role:
#   RUNTIME    - packages runtime modules as an executable or library.
#   BUILD_TOOL - provides a host executable invoked by the build.
#
# TARGET_TYPE describes the project's output shape, independently of its role:
#   EXECUTABLE or LIBRARY.
#
# Build tools extend the common contract with BUILD_STAGE and, optionally,
# BUILD_TOOL_CAPABILITY, BUILD_TOOL_OPTIONAL, and BUILD_TOOL_DEPENDENCY_MODULES.
# Their executable owns its own process entry point; declared engine modules are
# linked to the tool and staged beside its host executable.
#
# Runtime projects may override SHADER_BACKENDS. The default is selected for
# the host shader-cooking toolchain (Windows: Vulkan/D3D11/D3D12/OpenGL;
# macOS: Metal/OpenGL; Linux: Vulkan/OpenGL), not per individual shader.
function(telos_load_project_descriptor PROJECT_DIRECTORY)
    if(NOT EXISTS "${PROJECT_DIRECTORY}/Target.cmake")
        message(FATAL_ERROR
            "[Telos] Project descriptor not found: ${PROJECT_DIRECTORY}/Target.cmake")
    endif()

    # The project role is intentionally explicit. Do not silently infer RUNTIME:
    # every project must state whether it is a runtime project or a build tool.
    set(PROJECT_KIND "__TELOS_PROJECT_KIND_NOT_DECLARED__")

    # Defaults for optional/common properties.
    set(TARGET_TYPE "LIBRARY")
    set(DEVELOPER_ONLY OFF)
    set(ENTRY_POINT_MODULE "")
    set(BAKED_IN_MODULES "")
    set(BUILD_STAGE "")
    set(BUILD_TOOL_CAPABILITY "")
    set(BUILD_TOOL_OPTIONAL OFF)
    set(BUILD_TOOL_DEPENDENCY_MODULES "")
    set(SHADER_BACKENDS "")

    include("${PROJECT_DIRECTORY}/Target.cmake")

    if(PROJECT_KIND STREQUAL "__TELOS_PROJECT_KIND_NOT_DECLARED__")
        message(FATAL_ERROR
            "[Telos] Project '${PROJECT_DIRECTORY}' must explicitly declare PROJECT_KIND in Target.cmake (RUNTIME or BUILD_TOOL).")
    endif()

    if(NOT PROJECT_KIND STREQUAL "RUNTIME"
        AND NOT PROJECT_KIND STREQUAL "BUILD_TOOL")
        message(FATAL_ERROR
            "[Telos] Project '${PROJECT_DIRECTORY}' has unsupported PROJECT_KIND '${PROJECT_KIND}'.")
    endif()

    if(NOT TARGET_TYPE STREQUAL "EXECUTABLE"
        AND NOT TARGET_TYPE STREQUAL "LIBRARY")
        message(FATAL_ERROR
            "[Telos] Project '${PROJECT_DIRECTORY}' has unsupported TARGET_TYPE '${TARGET_TYPE}'. Use EXECUTABLE or LIBRARY.")
    endif()

    if(PROJECT_KIND STREQUAL "RUNTIME")
        if(NOT SHADER_BACKENDS)
            # Shader cooking runs as a host build tool. Only request backends
            # whose compiler toolchain is normally available on that host;
            # projects can explicitly override this list when cross-cooking.
            if(CMAKE_HOST_WIN32)
                set(SHADER_BACKENDS "Vulkan;Direct3D11;Direct3D12;OpenGL")
            elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
                set(SHADER_BACKENDS "Metal;OpenGL")
            elseif(CMAKE_HOST_UNIX)
                set(SHADER_BACKENDS "Vulkan;OpenGL")
            else()
                set(SHADER_BACKENDS "Vulkan")
            endif()
        endif()
        list(REMOVE_DUPLICATES SHADER_BACKENDS)
        foreach(SHADER_BACKEND IN LISTS SHADER_BACKENDS)
            if(NOT SHADER_BACKEND MATCHES "^(Vulkan|Direct3D11|Direct3D12|Metal|OpenGL)$")
                message(FATAL_ERROR
                    "[Telos] Project '${PROJECT_DIRECTORY}' declares unsupported SHADER_BACKENDS entry '${SHADER_BACKEND}'. Supported values are Vulkan, Direct3D11, Direct3D12, Metal, and OpenGL.")
            endif()
        endforeach()

        if(NOT BUILD_STAGE STREQUAL "" OR NOT BUILD_TOOL_CAPABILITY STREQUAL ""
            OR BUILD_TOOL_OPTIONAL OR BUILD_TOOL_DEPENDENCY_MODULES)
            message(FATAL_ERROR
                "[Telos] Runtime project '${PROJECT_DIRECTORY}' cannot declare build-tool-only properties.")
        endif()

        if(TARGET_TYPE STREQUAL "EXECUTABLE" AND NOT ENTRY_POINT_MODULE)
            message(FATAL_ERROR
                "[Telos] Executable project '${PROJECT_DIRECTORY}' must declare ENTRY_POINT_MODULE.")
        elseif(TARGET_TYPE STREQUAL "LIBRARY" AND NOT ENTRY_POINT_MODULE STREQUAL "")
            message(FATAL_ERROR
                "[Telos] Library project '${PROJECT_DIRECTORY}' must not declare ENTRY_POINT_MODULE.")
        endif()
    else()
        if(SHADER_BACKENDS)
            message(FATAL_ERROR
                "[Telos] Build-tool project '${PROJECT_DIRECTORY}' cannot declare SHADER_BACKENDS.")
        endif()
        if(NOT DEVELOPER_ONLY)
            message(FATAL_ERROR
                "[Telos] Build-tool project '${PROJECT_DIRECTORY}' must declare DEVELOPER_ONLY ON.")
        endif()
        if(NOT TARGET_TYPE STREQUAL "EXECUTABLE")
            message(FATAL_ERROR
                "[Telos] Build-tool project '${PROJECT_DIRECTORY}' must have TARGET_TYPE EXECUTABLE.")
        endif()
        if(NOT ENTRY_POINT_MODULE STREQUAL "")
            message(FATAL_ERROR
                "[Telos] Build-tool project '${PROJECT_DIRECTORY}' owns its own process entry point and must not declare ENTRY_POINT_MODULE.")
        endif()
        if(NOT BUILD_STAGE MATCHES "^[A-Z][A-Z0-9_]*$")
            message(FATAL_ERROR
                "[Telos] Build-tool project '${PROJECT_DIRECTORY}' must declare a valid BUILD_STAGE.")
        endif()
        if(NOT BUILD_TOOL_CAPABILITY STREQUAL ""
            AND NOT BUILD_TOOL_CAPABILITY MATCHES "^[A-Z][A-Z0-9_]*$")
            message(FATAL_ERROR
                "[Telos] Build-tool project '${PROJECT_DIRECTORY}' declares invalid BUILD_TOOL_CAPABILITY '${BUILD_TOOL_CAPABILITY}'.")
        endif()
        if(NOT BUILD_TOOL_OPTIONAL STREQUAL "ON" AND NOT BUILD_TOOL_OPTIONAL STREQUAL "OFF")
            message(FATAL_ERROR
                "[Telos] Build-tool project '${PROJECT_DIRECTORY}' must set BUILD_TOOL_OPTIONAL to ON or OFF.")
        endif()
        list(REMOVE_DUPLICATES BUILD_TOOL_DEPENDENCY_MODULES)
        foreach(DEPENDENCY_MODULE IN LISTS BUILD_TOOL_DEPENDENCY_MODULES)
            if(NOT DEPENDENCY_MODULE MATCHES "^[A-Za-z_][A-Za-z0-9_]*::[A-Za-z_][A-Za-z0-9_]*$")
                message(FATAL_ERROR
                    "[Telos] Build-tool project '${PROJECT_DIRECTORY}' declares invalid module dependency '${DEPENDENCY_MODULE}'. Use Project::Module.")
            endif()
        endforeach()
    endif()

    foreach(PROPERTY_NAME
            PROJECT_KIND TARGET_TYPE DEVELOPER_ONLY ENTRY_POINT_MODULE
            BAKED_IN_MODULES BUILD_STAGE BUILD_TOOL_CAPABILITY
            BUILD_TOOL_OPTIONAL BUILD_TOOL_DEPENDENCY_MODULES
            SHADER_BACKENDS)
        set(${PROPERTY_NAME} "${${PROPERTY_NAME}}" PARENT_SCOPE)
    endforeach()
endfunction()
