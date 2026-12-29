# ==============================================================================
# Copied into <Project>/Source/<Module>/CMakeLists.txt on every configure.
# Never edit that copy: this file is the source of truth.
#
# Runtime modules receive the standard public-header and module-entry-point
# boilerplate. A source folder may instead declare MODULE_KIND BUILD_TOOL in
# Build.cmake and provide a build executable without entering the runtime graph.
# ==============================================================================

get_filename_component(MODULE_NAME "${CMAKE_CURRENT_SOURCE_DIR}" NAME)

if(NOT MODULE_NAME MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR
            "[Telos] Module folder '${MODULE_NAME}' is not a valid C++ identifier. "
            "The folder name becomes the module name, so rename the folder.")
endif()

set(QUALIFIED_MODULE_NAME "${PARENT_PROJECT_NAME}_${MODULE_NAME}")
set(UNIQUE_TARGET_NAME "Module_${QUALIFIED_MODULE_NAME}")

# A module identity participates in module-sensitive template instantiations.
# Unlike the display name, this numeric token changes the C++ symbol identity,
# preventing the linker from merging different modules' ownership contexts.
string(SHA256 MODULE_ID_HASH "${QUALIFIED_MODULE_NAME}")
string(SUBSTRING "${MODULE_ID_HASH}" 0 16 MODULE_ID_HEX)
get_property(MODULE_ID_OWNER GLOBAL PROPERTY "TELOS_MODULE_ID_${MODULE_ID_HEX}")
if(MODULE_ID_OWNER AND NOT MODULE_ID_OWNER STREQUAL QUALIFIED_MODULE_NAME)
    message(FATAL_ERROR
            "[Telos] Module identity collision between '${MODULE_ID_OWNER}' and '${QUALIFIED_MODULE_NAME}'.")
endif()
set_property(GLOBAL PROPERTY "TELOS_MODULE_ID_${MODULE_ID_HEX}" "${QUALIFIED_MODULE_NAME}")

set(PUBLIC_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/Public")
set(PRIVATE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Private")
set(MODULE_CORE_H   "${PUBLIC_DIR}/${MODULE_NAME}.h")
set(MODULE_KIND "RUNTIME_MODULE")


set(LOADING_PHASE "PostEngineInit")
# Lifetime policy is an advanced opt-in. Ordinary modules default to Unloadable.
set(MODULE_LIFETIME_POLICY "Unloadable")
set(PUBLIC_DEPENDENCY_MODULES "")
set(PRIVATE_DEPENDENCY_MODULES "")
# Optional compile-only dependencies. These expose another module's public headers
# without linking its shared library or adding it to the runtime boot graph.
set(PUBLIC_INTERFACE_DEPENDENCY_MODULES "")
set(PRIVATE_INTERFACE_DEPENDENCY_MODULES "")
set(PUBLIC_THIRD_PARTY_DEPENDENCIES "")
set(THIRD_PARTY_DEPENDENCIES "")
set(PRECOMPILE_HEADERS "")
# Optional virtual package owned by this module. When set, CMake generates the
# module-name .gen.cpp contribution from Templates/ModulePackage.cpp.in.
set(MODULE_PACKAGE_PATH "")
# Optional ordering dependency: included in boot/package closure, not native linking.
set(RUNTIME_ONLY_DEPENDENCY_MODULES "")
include("${CMAKE_CURRENT_SOURCE_DIR}/Build.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Build.cmake")

# Build-tool source folders use the same discovery convention as runtime
# modules, but do not enter the engine module graph or receive runtime boilerplate.
if(MODULE_KIND STREQUAL "BUILD_TOOL")
    if(NOT PROJECT_KIND STREQUAL "BUILD_TOOL")
        message(FATAL_ERROR
            "[Telos] Source '${QUALIFIED_MODULE_NAME}' declares MODULE_KIND BUILD_TOOL, "
            "but its project is not PROJECT_KIND BUILD_TOOL.")
    endif()
    if(NOT TARGET "${PARENT_PROJECT_NAME}")
        message(FATAL_ERROR
            "[Telos] Build-tool source '${QUALIFIED_MODULE_NAME}' must define "
            "the project-named executable target '${PARENT_PROJECT_NAME}'.")
    endif()
    get_target_property(BUILD_TOOL_TARGET_TYPE "${PARENT_PROJECT_NAME}" TYPE)
    if(NOT BUILD_TOOL_TARGET_TYPE STREQUAL "EXECUTABLE")
        message(FATAL_ERROR
            "[Telos] Build-tool target '${PARENT_PROJECT_NAME}' must be an executable.")
    endif()
    set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_IS_RUNTIME_MODULE" OFF)
    return()
elseif(NOT MODULE_KIND STREQUAL "RUNTIME_MODULE")
    message(FATAL_ERROR
        "[Telos] Source '${QUALIFIED_MODULE_NAME}' has unsupported MODULE_KIND "
        "'${MODULE_KIND}'. Use RUNTIME_MODULE or BUILD_TOOL.")
endif()

set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_IS_RUNTIME_MODULE" ON)

# A package contribution is compiled as module code and registers through the
# object runtime. Keep that dependency implicit so a module that declares
# MODULE_PACKAGE_PATH does not need unrelated author source includes to build.
if(MODULE_PACKAGE_PATH)
    if(NOT "Engine::RObject" IN_LIST PUBLIC_DEPENDENCY_MODULES AND
       NOT "Engine::RObject" IN_LIST PRIVATE_DEPENDENCY_MODULES)
        list(APPEND PRIVATE_DEPENDENCY_MODULES "Engine::RObject")
    endif()
endif()

file(MAKE_DIRECTORY "${PUBLIC_DIR}")
file(MAKE_DIRECTORY "${PRIVATE_DIR}")
if(NOT EXISTS "${MODULE_CORE_H}")
    file(WRITE "${MODULE_CORE_H}"
        "#pragma once\n\n"
        "#include \"${MODULE_NAME}API.h\"\n\n"
        "// Module-wide public header, and the module's precompiled header.\n"
        "// Add module-wide includes here; put classes in their own headers.\n")
endif()

if(NOT MODULE_LIFETIME_POLICY MATCHES "^(Resident|Unloadable|Reloadable)$")
    message(FATAL_ERROR
            "[Telos] Module '${QUALIFIED_MODULE_NAME}' has invalid MODULE_LIFETIME_POLICY "
            "'${MODULE_LIFETIME_POLICY}'. Use Resident, Unloadable, or Reloadable.")
endif()

# Author-declared policy; BootGraph resolves native dependency constraints later.
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_DECLARED_LIFETIME_POLICY" "${MODULE_LIFETIME_POLICY}")

# Automated Self-Link Protection Pass
set(SELF_ALIAS  "${PARENT_PROJECT_NAME}::${MODULE_NAME}")
list(REMOVE_ITEM PUBLIC_DEPENDENCY_MODULES  "${SELF_ALIAS}" "${UNIQUE_TARGET_NAME}" "${MODULE_NAME}")
list(REMOVE_ITEM PRIVATE_DEPENDENCY_MODULES "${SELF_ALIAS}" "${UNIQUE_TARGET_NAME}" "${MODULE_NAME}")
list(REMOVE_ITEM PUBLIC_INTERFACE_DEPENDENCY_MODULES "${SELF_ALIAS}" "${UNIQUE_TARGET_NAME}" "${MODULE_NAME}")
list(REMOVE_ITEM PRIVATE_INTERFACE_DEPENDENCY_MODULES "${SELF_ALIAS}" "${UNIQUE_TARGET_NAME}" "${MODULE_NAME}")
list(REMOVE_ITEM RUNTIME_ONLY_DEPENDENCY_MODULES "${SELF_ALIAS}" "${UNIQUE_TARGET_NAME}" "${MODULE_NAME}")

# Register Module Metadata for Topological Boot Sorting & Phase Validation
set_property(GLOBAL APPEND PROPERTY "TELOS_ALL_REGISTERED_MODULES" "${UNIQUE_TARGET_NAME}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_QUALIFIED_NAME" "${QUALIFIED_MODULE_NAME}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PHASE" "${LOADING_PHASE}")
# Existing public/private dependencies are both native link dependencies and runtime
# ordering dependencies. Runtime-only dependencies extend the boot/package graph without
# creating an OS-level shared-library dependency.
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_DEPS" "${PUBLIC_DEPENDENCY_MODULES};${PRIVATE_DEPENDENCY_MODULES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_RUNTIME_ONLY_DEPS" "${RUNTIME_ONLY_DEPENDENCY_MODULES}")

# Harvest Source & Header Files
file(GLOB_RECURSE SOURCE_FILES LIST_DIRECTORIES false CONFIGURE_DEPENDS "${PRIVATE_DIR}/*.cpp")
file(GLOB_RECURSE HEADER_FILES LIST_DIRECTORIES false CONFIGURE_DEPENDS "${PUBLIC_DIR}/*.h" "${PUBLIC_DIR}/*.hpp")
file(GLOB_RECURSE PRIVATE_HEADER_FILES LIST_DIRECTORIES false CONFIGURE_DEPENDS "${PRIVATE_DIR}/*.h" "${PRIVATE_DIR}/*.hpp")

# Reflection is generated after all module targets exist, so the tool can use
# the complete dependency usage graph independent of directory traversal order.
set(MODULE_REFLECTION_HEADERS ${HEADER_FILES} ${PRIVATE_HEADER_FILES})
list(REMOVE_DUPLICATES MODULE_REFLECTION_HEADERS)
set(MODULE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/Generated")
file(MAKE_DIRECTORY "${MODULE_GENERATED_DIR}")
# Reflection output depends on the active compile definitions and include
# directories. Multi-config generators must not share generated state between
# Debug, Release, and other configurations.
# Keep each configuration's generated translation unit unique, but place it directly
# in the module binary directory. Visual Studio object-library references must
# resolve to the same object path that MSBuild assigns to this source; nesting the
# source under Generated/<CONFIG> causes the VS generator to emit a flattened
# TARGET_OBJECTS reference that does not match its nested ObjectFileName.
set(MODULE_REFLECTION_DIR "${MODULE_GENERATED_DIR}/$<CONFIG>")
set(MODULE_REFLECTION_CPP "${CMAKE_CURRENT_BINARY_DIR}/ModuleReflection-$<CONFIG>.cpp")
set(MODULE_REFLECTION_SCRIPT "${MODULE_REFLECTION_CPP}.cmake-$<CONFIG>")
set_source_files_properties("${MODULE_REFLECTION_CPP}" PROPERTIES GENERATED TRUE)

# A module package is generated as a module-named translation unit rather than
# being hand-written into the module's lifecycle/source file. Its startup
# contribution is registered before HeaderTool-generated class contributions.
if(MODULE_PACKAGE_PATH)
    if(NOT MODULE_PACKAGE_PATH MATCHES "^/[^/]+(/[^/]+)*$")
        message(FATAL_ERROR
            "[Telos] Module '${QUALIFIED_MODULE_NAME}' has invalid MODULE_PACKAGE_PATH "
            "'${MODULE_PACKAGE_PATH}'. Use an absolute package path without a trailing slash.")
    endif()

    set(MODULE_PACKAGE_CPP "${MODULE_GENERATED_DIR}/${MODULE_NAME}.gen.cpp")
    configure_file(
        "${CMAKE_SOURCE_DIR}/Templates/ModulePackage.cpp.in"
        "${MODULE_PACKAGE_CPP}"
        @ONLY
    )
    list(APPEND SOURCE_FILES "${MODULE_PACKAGE_CPP}")
endif()

# Every runtime module owns an explicit lifecycle implementation in its
# module-named private source file. Do not synthesize a fallback: missing module
# implementations are configuration errors, not an invitation to silently replace
# the module's responsibilities with a generic class.
set(MODULE_ENTRY_POINT_SOURCE "${PRIVATE_DIR}/${MODULE_NAME}.cpp")
if(NOT EXISTS "${MODULE_ENTRY_POINT_SOURCE}")
    message(FATAL_ERROR
        "[Telos] Runtime module '${QUALIFIED_MODULE_NAME}' is missing its explicit "
        "module implementation source '${MODULE_ENTRY_POINT_SOURCE}'.")
endif()

file(READ "${MODULE_ENTRY_POINT_SOURCE}" MODULE_ENTRY_POINT_CONTENT)
foreach(REQUIRED_MODULE_TOKEN
        "class "
        ": public IModuleInterface"
        "StartupModule() override"
        "ShutdownModule() override"
        "IMPLEMENT_MODULE(")
    string(FIND "${MODULE_ENTRY_POINT_CONTENT}" "${REQUIRED_MODULE_TOKEN}" REQUIRED_TOKEN_POSITION)
    if(REQUIRED_TOKEN_POSITION EQUAL -1)
        message(FATAL_ERROR
            "[Telos] '${MODULE_ENTRY_POINT_SOURCE}' must define an explicit "
            "IModuleInterface implementation with StartupModule(), ShutdownModule(), "
            "and IMPLEMENT_MODULE(...).")
    endif()
endforeach()

# IMPLEMENT_MODULE must live in the module-named entry source, never in an
# unrelated translation unit. This keeps the module's exported ABI unambiguous.
foreach(SOURCE_FILE IN LISTS SOURCE_FILES)
    if(NOT "${SOURCE_FILE}" STREQUAL "${MODULE_ENTRY_POINT_SOURCE}")
        file(READ "${SOURCE_FILE}" MODULE_SOURCE_CONTENT)
        string(FIND "${MODULE_SOURCE_CONTENT}" "IMPLEMENT_MODULE(" MODULE_ENTRY_POINT_POSITION)
        if(NOT MODULE_ENTRY_POINT_POSITION EQUAL -1)
            message(FATAL_ERROR
                "[Telos] '${SOURCE_FILE}' contains IMPLEMENT_MODULE(...), but the "
                "entry point must be defined only in '${MODULE_ENTRY_POINT_SOURCE}'.")
        endif()
    endif()
endforeach()

# Generated registrations are appended after custom entry-point source scanning.
list(APPEND SOURCE_FILES "${MODULE_REFLECTION_CPP}")

# Target Runtime Registration
add_library(${UNIQUE_TARGET_NAME} SHARED ${SOURCE_FILES} ${HEADER_FILES} ${PRIVATE_HEADER_FILES})

# The workspace-level reflection prebuild target generates this source before compilation.
target_compile_definitions(${UNIQUE_TARGET_NAME} PRIVATE
        TELOS_CURRENT_MODULE_NAME="${QUALIFIED_MODULE_NAME}"
        TELOS_CURRENT_MODULE_ID=0x${MODULE_ID_HEX}ULL
        TELOS_CURRENT_MODULE_PATH_NAME="${PARENT_PROJECT_NAME}::${MODULE_NAME}"
)
add_library(${PARENT_PROJECT_NAME}::${MODULE_NAME} ALIAS ${UNIQUE_TARGET_NAME})

# Every module also publishes a header-only usage target. It carries public include paths,
# language requirements, and transitive public API requirements, but never links the module DLL.
set(API_TARGET "${UNIQUE_TARGET_NAME}_API")
add_library(${API_TARGET} INTERFACE)
add_library(${PARENT_PROJECT_NAME}::${MODULE_NAME}API ALIAS ${API_TARGET})
set_target_properties(${API_TARGET} PROPERTIES FOLDER "Modules")
target_include_directories(${API_TARGET} INTERFACE
        "${PUBLIC_DIR}"
        "${CMAKE_CURRENT_BINARY_DIR}/Public"
        "${MODULE_GENERATED_DIR}"
        "${MODULE_REFLECTION_DIR}"
)
target_compile_features(${API_TARGET} INTERFACE cxx_std_20)

set_target_properties(${UNIQUE_TARGET_NAME} PROPERTIES
        OUTPUT_NAME "Telos-${PARENT_PROJECT_NAME}-${MODULE_NAME}"
        FOLDER "Modules"
        EXCLUDE_FROM_ALL TRUE
        # Each dynamic module must keep its own copy of inline module state
        # (IMPLEMENT_MODULE's wrapper, module contribution registries, TClassReflection<T>).
        # Windows DLLs do that by default. On Linux/macOS, default-visibility symbols with the same name are
        # merged across shared libraries at load time, so one module's copy would serve all of
        # them. Hidden by default; the generated <Module>_API macro exports what is meant to be
        # shared.
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
)

include(GenerateExportHeader)
generate_export_header(${UNIQUE_TARGET_NAME}
        EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/Public/${MODULE_NAME}API.h"
        EXPORT_MACRO_NAME "${MODULE_NAME}_API"
        NO_EXPORT_MACRO_NAME "${MODULE_NAME}_PRIVATE"
        DEPRECATED_MACRO_NAME "${MODULE_NAME}_DEPRECATED"
)

target_include_directories(${UNIQUE_TARGET_NAME}
        PRIVATE
            "${PRIVATE_DIR}"
            "${MODULE_GENERATED_DIR}"
            "${MODULE_REFLECTION_DIR}"
)
# Propagate this module's own public API to consumers without making them link it.
target_link_libraries(${UNIQUE_TARGET_NAME} PUBLIC ${API_TARGET})

# A normal public module dependency remains a native link dependency, but its API usage
# requirements are also carried by this module's API target for compile-only consumers.
foreach(DEP IN LISTS PUBLIC_DEPENDENCY_MODULES PUBLIC_INTERFACE_DEPENDENCY_MODULES)
    target_link_libraries(${API_TARGET} INTERFACE "${DEP}API")
endforeach()
# Third-party requirements used by public headers belong to the API target as well.
if(PUBLIC_THIRD_PARTY_DEPENDENCIES)
    target_link_libraries(${API_TARGET} INTERFACE ${PUBLIC_THIRD_PARTY_DEPENDENCIES})
endif()
# Private compile-only dependencies are visible only while building this module.
foreach(DEP IN LISTS PRIVATE_INTERFACE_DEPENDENCY_MODULES)
    target_link_libraries(${UNIQUE_TARGET_NAME} PRIVATE "${DEP}API")
endforeach()

# GCC does not keep '#pragma once' state across a precompiled header: a header that went in through
# the PCH is defined a second time when a .cpp includes it again ("multiple definition of ...").
# Skip the PCH on GCC until the headers use classic include guards. MSVC and Clang are fine.
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_precompile_headers(${UNIQUE_TARGET_NAME} PRIVATE "${MODULE_CORE_H}")
    if(PRECOMPILE_HEADERS)
        target_precompile_headers(${UNIQUE_TARGET_NAME} PRIVATE ${PRECOMPILE_HEADERS})
    endif()
endif()

if(PUBLIC_DEPENDENCY_MODULES)
    target_link_libraries(${UNIQUE_TARGET_NAME} PUBLIC ${PUBLIC_DEPENDENCY_MODULES})
endif()
if(PRIVATE_DEPENDENCY_MODULES)
    target_link_libraries(${UNIQUE_TARGET_NAME} PRIVATE ${PRIVATE_DEPENDENCY_MODULES})
endif()
if(PUBLIC_THIRD_PARTY_DEPENDENCIES)
    target_link_libraries(${UNIQUE_TARGET_NAME} PUBLIC ${PUBLIC_THIRD_PARTY_DEPENDENCIES})
endif()
if(THIRD_PARTY_DEPENDENCIES)
    target_link_libraries(${UNIQUE_TARGET_NAME} PRIVATE ${THIRD_PARTY_DEPENDENCIES})
endif()
 
# Preserve the module's complete build description for executable-specific baked variants.
# The normal SHARED target remains available for library projects and dynamic packaging.
set(MODULE_PRECOMPILE_HEADERS_ABSOLUTE "")
foreach(PRECOMPILE_HEADER IN LISTS PRECOMPILE_HEADERS)
    if(PRECOMPILE_HEADER MATCHES "^\\$<")
        list(APPEND MODULE_PRECOMPILE_HEADERS_ABSOLUTE "${PRECOMPILE_HEADER}")
    else()
        get_filename_component(PRECOMPILE_HEADER_ABSOLUTE "${PRECOMPILE_HEADER}" ABSOLUTE
            BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        list(APPEND MODULE_PRECOMPILE_HEADERS_ABSOLUTE "${PRECOMPILE_HEADER_ABSOLUTE}")
    endif()
endforeach()
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_SOURCE_FILES" "${SOURCE_FILES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_HEADER_FILES" "${HEADER_FILES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PRIVATE_DIR" "${PRIVATE_DIR}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_MODULE_CORE_H" "${MODULE_CORE_H}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PRECOMPILE_HEADERS" "${MODULE_PRECOMPILE_HEADERS_ABSOLUTE}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PUBLIC_DEPS" "${PUBLIC_DEPENDENCY_MODULES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PRIVATE_DEPS" "${PRIVATE_DEPENDENCY_MODULES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PUBLIC_INTERFACE_DEPS" "${PUBLIC_INTERFACE_DEPENDENCY_MODULES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PRIVATE_INTERFACE_DEPS" "${PRIVATE_INTERFACE_DEPENDENCY_MODULES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_PUBLIC_THIRD_PARTY" "${PUBLIC_THIRD_PARTY_DEPENDENCIES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_THIRD_PARTY" "${THIRD_PARTY_DEPENDENCIES}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_API_TARGET" "${API_TARGET}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_MODULE_NAME" "${MODULE_NAME}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_MODULE_ID_HEX" "${MODULE_ID_HEX}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_MODULE_PATH_NAME" "${PARENT_PROJECT_NAME}::${MODULE_NAME}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_GENERATED_DIR" "${MODULE_REFLECTION_DIR}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_REFLECTION_HEADERS" "${MODULE_REFLECTION_HEADERS}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_REFLECTION_SOURCE" "${MODULE_REFLECTION_CPP}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_REFLECTION_SCRIPT" "${MODULE_REFLECTION_SCRIPT}")
set_property(GLOBAL PROPERTY "${UNIQUE_TARGET_NAME}_REFLECTION_NAME" "${QUALIFIED_MODULE_NAME}")
