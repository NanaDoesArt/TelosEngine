# Developer-only shader cooking frontend. The compiler and shader rules remain in Engine::Shaders.
set(PROJECT_KIND "BUILD_TOOL")
set(TARGET_TYPE "EXECUTABLE")
set(DEVELOPER_ONLY ON)
set(ENTRY_POINT_MODULE "")
set(BAKED_IN_MODULES "")
set(BUILD_STAGE "PRE_BUILD")
set(BUILD_TOOL_CAPABILITY "SHADER_COOKING")
set(BUILD_TOOL_OPTIONAL ON)
set(BUILD_TOOL_DEPENDENCY_MODULES
    Engine::Shaders
)
