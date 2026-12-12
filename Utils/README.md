# Prebuilt tools

This directory holds prebuilt host tools so contributors do not need the host
toolchains that maintain them. `PreBuild.cmake` looks here first and falls back
to a source build when a binary is missing.

## Reflection header tool

Expected layout:

```
Utils/
  TelosReflectionHeaderTool[.exe]
  clang-resource/            # optional; Clang builtin headers
    include/
      stddef.h
      ...
```

A platform-specific subdirectory such as `Utils/Linux-x86_64/` or
`Utils/Windows-AMD64/` is searched first, so one tree can carry binaries for
more than one target. The flat layout above is the fallback.

Maintainers can stage a complete distribution from a source build with
`cmake --install <build-directory> --prefix <output-directory>`. This installs
the executable, runtime dependencies, and Clang builtin headers in the layout
above. CI validates the staged package by configuring a second workspace that
does not build HeaderTool from source.

`TelosReflectionHeaderTool` locates Clang's builtin headers in this order:

1. `TELOS_CLANG_RESOURCE_DIR` environment variable
2. `CLANG_RESOURCE_DIR` compiled into the tool
3. `<tool directory>/clang-resource`
4. `<tool directory>/lib/clang/<version>` or `../lib/clang/<version>`
5. Clang's compiled-in default resource path

When the headers are supplied through `clang-resource/`, the directory is
self-contained and engine users do not need an LLVM installation. The binary
must be built for the target platform; commit one file per platform or use a
platform-specific subdirectory in a downstream distribution.

Force a source build with:

```sh
cmake -S . -B Intermediate/Build/<preset> -DTELOS_PREBUILD_FROM_SOURCE=ON
```
