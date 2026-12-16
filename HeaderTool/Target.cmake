# This project contributes an engine-internal executable that participates
# in the workspace pre-build stage. Normal engine configurations consume the
# checked-in platform distribution from BuildTools/ instead of configuring it.
set(PROJECT_KIND "BUILD_TOOL")
set(BUILD_STAGE "PRE_BUILD")
set(BUILD_TOOL_CAPABILITY "REFLECTION")
set(DEVELOPER_ONLY ON)
