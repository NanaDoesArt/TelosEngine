# Mandatory Project Target Descriptor
# Host-side reflection tooling. This project is configured only when engine
# maintainers explicitly enable TELOS_PREBUILD_FROM_SOURCE. Normal engine
# builds use the checked-in platform executable and do not configure this source.
set(PREBUILD_STEP ON)
set(PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")
