# Prebuilt tools

This directory holds prebuilt host tools so contributors do not need the host
toolchains that maintain them. `PreBuild.cmake` looks here first and falls back
to a source build when a binary is missing.

## Reflection header tool

Expected layout:

```
BuildTools/
  TelosReflectionHeaderTool[.exe]
  clang-resource/            # optional; Clang builtin headers
    include/
      stddef.h
      ...
```

A platform-specific subdirectory such as `BuildTools/Linux-x86_64/` or
`BuildTools/Windows-AMD64/` is searched first, so one tree can carry binaries for
more than one target. The flat layout above is the fallback.

`TelosReflectionHeaderTool` locates Clang's builtin headers in this order:

1. `TELOS_CLANG_RESOURCE_DIR` environment variable
2. `CLANG_RESOURCE_DIR` compiled into the tool
3. `<tool directory>/clang-resource`
4. `<tool directory>/lib/clang/<version>` or `../lib/clang/<version>`
5. Clang's compiled-in default resource path

When the headers are supplied through `clang-resource/`, the package is
self-contained with respect to Clang's builtin headers. The HeaderTool source build writes the Release executable and its matching
Clang builtin headers directly into the platform-specific directory. The
workspace selects that executable automatically on later configurations. If it
is missing, CMake builds HeaderTool from source and places the output here.

Force a source build with:

```sh
cmake -S . -B Intermediate/Build/<preset> -DTELOS_PREBUILD_FROM_SOURCE=ON
```
