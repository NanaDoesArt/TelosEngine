# Mandatory Project Target Descriptor
# Host-side reflection tooling is an engine-internal project. Its source target
# is available only when TELOS_ENGINE_DEVELOPER is enabled. Ordinary engine
# builds use the checked-in platform executable from BuildTools instead.
set(DEVELOPER_ONLY ON)
set(PREBUILD_STEP ON)
set(PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")
