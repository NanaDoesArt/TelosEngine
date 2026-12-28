# Standalone renderer integration harness. Its project-local Slang shaders are
# cooked by the developer-only ShaderCooker, so keep this test executable out
# of ordinary game workspaces. Engine developers can include it by enabling
# TELOS_ENGINE_DEVELOPER, which also builds ShaderCooker from source.
set(PROJECT_KIND "RUNTIME")
set(TARGET_TYPE "EXECUTABLE")
set(DEVELOPER_ONLY ON)
set(ENTRY_POINT_MODULE "Engine::Launch")
set(BAKED_IN_MODULES "")
