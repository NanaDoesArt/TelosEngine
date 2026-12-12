# ==============================================================================
# Workspace pre-build stage descriptor.
#
# A project participates in the pre-build stage by setting
#
#     set(PREBUILD_STEP ON)
#
# in its Target.cmake. Pre-build projects are host-side tools: they are not
# packaged, their modules do not join the boot graph, and they are configured
# before the runtime projects.
#
# A prebuilt executable may be checked in under TELOS_PREBUILD_PREBUILT_DIR
# (BuildTools/ by default). When it is present the workspace uses it as-is and never
# configures the pre-build project, so engine users do not need the project's
# host toolchain (for example LLVM/Clang). Maintainers can force a source build
# with -DTELOS_PREBUILD_FROM_SOURCE=ON.
# ==============================================================================

# Project whose Target.cmake sets PREBUILD_STEP ON.
# Leave empty to select the only project that declares PREBUILD_STEP.
set(TELOS_PREBUILD_PROJECT "HeaderTool")

# Executable produced by the pre-build project. The prebuilt copy is looked up
# as <TELOS_PREBUILD_PREBUILT_DIR>/<TELOS_PREBUILD_EXECUTABLE><executable suffix>.
set(TELOS_PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")

# Directory that may contain a platform-specific prebuilt executable.
set(TELOS_PREBUILD_PREBUILT_DIR "${CMAKE_SOURCE_DIR}/BuildTools")

option(TELOS_PREBUILD_FROM_SOURCE
    "Build the pre-build project from source instead of using the prebuilt executable" OFF)
