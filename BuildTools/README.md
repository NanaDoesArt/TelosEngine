# BuildTools

This directory is the release-output root for host-side build tools. CMake
places each tool in a platform-specific subdirectory and reuses that executable
on subsequent configurations.

## Reflection Header Tool

The HeaderTool Release output is:

```
BuildTools/
  Windows-AMD64/
    TelosReflectionHeaderTool.exe
    clang-resource/include/...
    *.dll
  Linux-x86_64/
    TelosReflectionHeaderTool
    clang-resource/include/...
```

The exact platform directory is selected from CMake's system name and processor.
The workspace checks this location before configuring the HeaderTool project.
If the executable is absent, the pre-build stage builds HeaderTool from source
and writes the Release output here. Set
`-DTELOS_PREBUILD_FROM_SOURCE=ON` to force a source rebuild.

The executable's Clang builtin headers are copied into
`clang-resource/include` beside the binary. On Windows, required runtime DLLs
are copied beside the executable as well.

The tool locates Clang's builtin headers in this order:

1. `TELOS_CLANG_RESOURCE_DIR` environment variable
2. `CLANG_RESOURCE_DIR` compiled into the tool
3. `<tool directory>/clang-resource`
4. `<tool directory>/lib/clang/<version>` or `../lib/clang/<version>`
5. Clang's compiled-in default resource path
