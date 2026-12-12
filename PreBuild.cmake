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
# Engine-maintained, platform-specific binaries are checked into BuildTools/.
# Engine users consume those binaries and never configure HeaderTool or install
# LLVM/Clang. A missing binary is a packaging error, not an implicit source-build
# fallback. Engine maintainers can explicitly build HeaderTool from source with
# -DTELOS_PREBUILD_FROM_SOURCE=ON.
# ==============================================================================

# Project whose Target.cmake sets PREBUILD_STEP ON.
# Leave empty to select the only project that declares PREBUILD_STEP.
set(TELOS_PREBUILD_PROJECT "HeaderTool")

# Executable produced by the pre-build project. The prebuilt copy is looked up
# as <TELOS_PREBUILD_PREBUILT_DIR>/<TELOS_PREBUILD_EXECUTABLE><executable suffix>.
set(TELOS_PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")

# Directory containing the checked-in, platform-specific executable and runtime files.
set(TELOS_PREBUILD_PREBUILT_DIR "${CMAKE_SOURCE_DIR}/BuildTools")

option(TELOS_PREBUILD_FROM_SOURCE
    "Build the pre-build project from source instead of using the prebuilt executable" OFF)
