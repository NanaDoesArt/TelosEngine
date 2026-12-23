# This source folder contributes a host build-tool executable, not a runtime module.
set(MODULE_KIND "BUILD_TOOL")

add_executable(${PARENT_PROJECT_NAME} EXCLUDE_FROM_ALL
    "${PRIVATE_DIR}/Main.cpp")
target_compile_features(${PARENT_PROJECT_NAME} PRIVATE cxx_std_20)
