# Standalone developer test runner for the Core/Reflection/Serialization stack.
set(PROJECT_KIND "BUILD_TOOL")
set(TARGET_TYPE "EXECUTABLE")
set(DEVELOPER_ONLY ON)
set(ENTRY_POINT_MODULE "")
set(BAKED_IN_MODULES "")
set(BUILD_STAGE "SERIALIZATION_TESTS")
set(BUILD_TOOL_OPTIONAL ON)
set(BUILD_TOOL_DEPENDENCY_MODULES
    Engine::Core
    Engine::Reflection
    Engine::Serialization
)
