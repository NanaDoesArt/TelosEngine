# Reflection Header Tool

`TelosReflectionHeaderTool` uses Clang's C++ frontend (LibTooling) to discover
reflected declarations from the compiler's AST. It does not infer namespaces,
class nesting, or declarations from source text.

## Pre-build stage

HeaderTool is a pre-build project. It declares this in `Target.cmake`:

```cmake
set(PREBUILD_STEP ON)
set(PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")
```

The workspace descriptor `PreBuild.cmake` selects the project and looks for a
prebuilt executable in `BuildTools/`:

```
BuildTools/<system>-<processor>/TelosReflectionHeaderTool[.exe]
BuildTools/<system>-<processor>/clang-resource/include/...
```

Normal engine builds use the checked-in executable. Engine developers opt in
to source-built tooling with `-DTELOS_ENGINE_DEVELOPER=ON`, then build the
aggregate `TelosEngineDeveloper` target. This enables the HeaderTool source
project in an isolated host-tools configuration. This keeps developer-tool setup
independent of runtime dependencies; configure the regular engine workspace
separately when building the engine itself. The lower-level
`TELOS_PREBUILD_FROM_SOURCE` option remains available for isolated
maintainer/CI workflows.

## Source build dependency

A source build requires LLVM 19.1.7 / Clang development files, including
`LLVMConfig.cmake`, `ClangConfig.cmake`, Clang LibTooling libraries, a
matching Clang executable, and the resource headers. Windows can download the
pinned development archive automatically; Linux developers must install the
matching LLVM/Clang development packages (for example, the LLVM 19 packages
listed in `BuildTools/README.md`).

If LLVM is installed outside the standard package paths, configure with its
installation prefix:

```sh
cmake -S . -B Intermediate/Build/engine-developer \
  -DTELOS_ENGINE_DEVELOPER=ON \
  -DTELOS_LLVM_ROOT=/path/to/llvm
cmake --build Intermediate/Build/engine-developer \
  --target TelosEngineDeveloper --config Release
```

LLVM and Clang are build dependencies of the host tool only. Engine modules
and packaged applications do not link against them.

The tool parses each reflected header with the module's include directories and
preprocessor definitions collected from its CMake target dependency graph.
Configuration-dependent inputs produce configuration-specific registration
sources and sidecars, so multi-config generators never share generated state
between Debug and Release. The module's normal compiler still builds the
generated registration translation unit.

## Clang builtin headers

A source build receives the matching Clang resource directory from CMake. A
prebuilt tool locates it relative to its own executable, so the distributed
tool is self-contained.
