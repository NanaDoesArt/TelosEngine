# Build dependencies

Telos uses one dependency acquisition path for engine and build-tool dependencies:
pinned source inputs resolved through telos_resolve_dependency().

Each dependency declares one of:

- A Git repository and pinned tag or commit.
- A source archive URL and its SHA-256 digest.
- A SOURCE_SETUP callback for a host SDK or another dependency that must be
  discovered or bootstrapped by its owning project.

Source dependencies are populated through CMake FetchContent. Archive
downloads are hash-verified, Git inputs are pinned by their declared revision,
and dependency-specific CMake options are applied by the declaration. The
resolver then verifies that every declared public target exists. A
SOURCE_SETUP callback may add a small adapter target when an upstream
source project does not provide the target expected by Telos.

There is no source-versus-package provider switch. Ordinary project builds and
engine-developer builds use the same dependency declarations and the same
acquisition path. TELOS_ENGINE_DEVELOPER controls whether developer-only
build-tool projects such as HeaderTool are built from source; it does not
change how runtime dependencies are acquired.

Dependencies are cached by CMake under the build tree's FetchContent directory
(_deps). Removing the build tree removes the local dependency cache; a new
checkout repopulates it from the pinned inputs during configuration.

## Declaration example

    telos_resolve_dependency(example
        VERSION 1.2.3
        SOURCE_GIT_REPOSITORY https://github.com/example/example.git
        SOURCE_GIT_TAG v1.2.3
        SOURCE_OPTIONS
            EXAMPLE_BUILD_TESTS=OFF
        TARGETS Example::Example
    )

For a source archive, use SOURCE_URL with SOURCE_URL_SHA256. For a
header-only upstream project that has no consumer CMake project, use
SOURCE_SUBDIR to select a non-building subdirectory and provide a
SOURCE_SETUP callback that creates its interface target. Host SDK setup
callbacks receive the dependency name and the source/build directories; those
directories are empty when no source is fetched.

Engine dependencies are declared in Engine/Dependencies.cmake. HeaderTool's
host-only LLVM development dependency is declared in
HeaderTool/Dependencies.cmake, and is only resolved when the developer-only
HeaderTool project is built.
