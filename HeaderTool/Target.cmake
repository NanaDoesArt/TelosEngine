# Mandatory Project Target Descriptor
# Host-side reflection tooling. This project runs in the pre-build stage and is
# only configured when a prebuilt executable is unavailable or a source build
# is explicitly requested.
set(PREBUILD_STEP ON)
set(PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")
