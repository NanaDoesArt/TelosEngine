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

`TelosReflectionHeaderTool` locates Clang's builtin headers in this order:

1. `TELOS_CLANG_RESOURCE_DIR` environment variable
2. `CLANG_RESOURCE_DIR` compiled into the tool
3. `<tool directory>/clang-resource`
4. `<tool directory>/lib/clang/<version>` or `../lib/clang/<version>`
5. Clang's compiled-in default resource path

When the headers are supplied through `clang-resource/`, the package is
self-contained with respect to Clang's builtin headers. The CI workflow
`.github/workflows/reflection-header-tool.yml` builds platform packages and
publishes them as workflow artifacts. Each package contains the executable and
its resource headers (plus the required LLVM shared libraries on Linux).

Extract the matching artifact into one of these directories:

- `Utils/Windows-AMD64/`
- `Utils/Linux-x86_64/`

The workspace checks the platform-specific directory before the flat
`Utils/` fallback. Once extracted, ordinary configuration selects the
prebuilt executable and does not configure the HeaderTool project. The CI
workflow also configures a clean workspace against each package to validate
that path.

Force a source build with:

```sh
cmake -S . -B Intermediate/Build/<preset> -DTELOS_PREBUILD_FROM_SOURCE=ON
```
