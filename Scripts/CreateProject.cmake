# Usage: cmake -P Scripts/CreateProject.cmake -- <ProjectName> [EXECUTABLE|LIBRARY]
get_filename_component(ROOT_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# Find arguments passed after "--"
set(POS_ARGS "")
set(AFTER_DASH FALSE)
math(EXPR LAST_IDX "${CMAKE_ARGC} - 1")
foreach(I RANGE 0 ${LAST_IDX})
    if(AFTER_DASH)
        list(APPEND POS_ARGS "${CMAKE_ARGV${I}}")
    elseif(CMAKE_ARGV${I} STREQUAL "--")
        set(AFTER_DASH TRUE)
    endif()
endforeach()

list(LENGTH POS_ARGS ARG_COUNT)
if(ARG_COUNT LESS 1 OR ARG_COUNT GREATER 2)
    message(FATAL_ERROR "Usage: cmake -P Scripts/CreateProject.cmake -- <ProjectName> [EXECUTABLE|LIBRARY]")
endif()

list(GET POS_ARGS 0 PROJ_NAME)
if(NOT PROJ_NAME MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR "Project name '${PROJ_NAME}' must be a valid C++ identifier.")
endif()

set(TARGET_TYPE "EXECUTABLE")
if(ARG_COUNT EQUAL 2)
    list(GET POS_ARGS 1 TARGET_TYPE)
    string(TOUPPER "${TARGET_TYPE}" TARGET_TYPE)
endif()
if(NOT TARGET_TYPE STREQUAL "EXECUTABLE" AND NOT TARGET_TYPE STREQUAL "LIBRARY")
    message(FATAL_ERROR "Unsupported project target type '${TARGET_TYPE}'. Use EXECUTABLE or LIBRARY.")
endif()

set(ENTRY_POINT_MODULE "")
if(TARGET_TYPE STREQUAL "EXECUTABLE")
    set(ENTRY_POINT_MODULE "Engine::Launch")
endif()

set(PROJ_DIR "${ROOT_DIR}/${PROJ_NAME}")
if(EXISTS "${PROJ_DIR}/Target.cmake")
    message(FATAL_ERROR "Project '${PROJ_NAME}' already exists at ${PROJ_DIR}")
endif()

# 1. Create Project Target.cmake
file(MAKE_DIRECTORY "${PROJ_DIR}/Source")
file(WRITE "${PROJ_DIR}/Target.cmake"
        "# Project role and output contract.\n"
        "set(PROJECT_KIND \"RUNTIME\")\n"
        "set(TARGET_TYPE \"${TARGET_TYPE}\") # EXECUTABLE or LIBRARY\n"
        "set(DEVELOPER_ONLY OFF)\n"
        "set(ENTRY_POINT_MODULE \"${ENTRY_POINT_MODULE}\") # Required for EXECUTABLE projects\n"
        "set(BAKED_IN_MODULES \"\")\n"
)

# 2. Scaffold the project's default configuration from the shared templates.
# The script does not interpret template names or project identity; it simply
# copies every available INI template and preserves any existing project file.
file(GLOB CONFIG_TEMPLATES "${ROOT_DIR}/Templates/Config/*.ini")
if(CONFIG_TEMPLATES)
    set(PROJECT_CONFIG_DIR "${PROJ_DIR}/Config")
    file(MAKE_DIRECTORY "${PROJECT_CONFIG_DIR}")
    foreach(CONFIG_TEMPLATE IN LISTS CONFIG_TEMPLATES)
        get_filename_component(CONFIG_FILENAME "${CONFIG_TEMPLATE}" NAME)
        if(NOT EXISTS "${PROJECT_CONFIG_DIR}/${CONFIG_FILENAME}")
            file(COPY_FILE
                "${CONFIG_TEMPLATE}"
                "${PROJECT_CONFIG_DIR}/${CONFIG_FILENAME}"
                ONLY_IF_DIFFERENT
            )
        endif()
    endforeach()
endif()

# 3. Scaffold the mandatory default module (${PROJ_NAME}::${PROJ_NAME})
set(MOD_DIR "${PROJ_DIR}/Source/${PROJ_NAME}")
file(MAKE_DIRECTORY "${MOD_DIR}/Public")
file(MAKE_DIRECTORY "${MOD_DIR}/Private")
file(WRITE "${MOD_DIR}/Build.cmake"
        "# Module Build Dependencies & Boot Stage\n"
        "# Loading Phases: PreDefault, Default, PostEngineInit\n"
        "set(LOADING_PHASE \"PostEngineInit\")\n"
        "set(MODULE_PACKAGE_PATH \"/${PROJ_NAME}/${PROJ_NAME}\")\n\n"
        "set(PUBLIC_DEPENDENCY_MODULES\n"
        ")\n\n"
        "set(PRIVATE_DEPENDENCY_MODULES\n"
        "    Engine::Core\n"
        ")\n\n"
        "set(PUBLIC_THIRD_PARTY_DEPENDENCIES\n"
        ")\n\n"
        "set(THIRD_PARTY_DEPENDENCIES\n"
        ")\n"
)

# Every runtime module owns an explicit lifecycle implementation in its
# module-named private source file.
file(WRITE "${MOD_DIR}/Private/${PROJ_NAME}.cpp"
        "#include \"Core.h\"\n"
        "\n"
        "class F${PROJ_NAME}Module : public IModuleInterface\n"
        "{\n"
        "public:\n"
        "    bool StartupModule() override\n"
        "    {\n"
        "        TELOS_LOG(LogCore, Verbose, \"[${PROJ_NAME}_${PROJ_NAME}] Module started!\");\n"
        "        return true;\n"
        "    }\n"
        "\n"
        "    void ShutdownModule() override\n"
        "    {\n"
        "        TELOS_LOG(LogCore, Verbose, \"[${PROJ_NAME}_${PROJ_NAME}] Module shutting down!\");\n"
        "    }\n"
        "};\n"
        "\n"
        "IMPLEMENT_MODULE(F${PROJ_NAME}Module)\n"
)

message(STATUS "[Telos] Created project '${PROJ_NAME}' (${TARGET_TYPE}) with default module '${PROJ_NAME}::${PROJ_NAME}'.")
if(PROJECT_CONFIG_DIR)
    message(STATUS "[Telos] Created project configuration templates in '${PROJECT_CONFIG_DIR}'.")
endif()
message(STATUS "[Telos] Reload CMake to add it to your IDE.")