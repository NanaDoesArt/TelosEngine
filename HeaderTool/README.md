# Reflection Header Tool

`TelosReflectionHeaderTool` uses Clang's C++ frontend (LibTooling) to discover reflected declarations from the compiler's AST. It does not infer namespaces, class nesting, or declarations from source text.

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

The HeaderTool source build writes its Release executable directly into
`BuildTools/<system>-<processor>/`, alongside its Clang builtin headers. The
workspace automatically uses that output on subsequent configurations. If the
platform executable is absent, CMake builds HeaderTool from source; use
`-DTELOS_PREBUILD_FROM_SOURCE=ON` to force that path even when an output exists.

## Source build dependency

A source build requires an LLVM/Clang development package that exports
`LLVMConfig.cmake` and `ClangConfig.cmake`, including the Clang LibTooling
libraries. Configure CMake with the package prefix or explicit package
directories when they are not in the default search path, for example:

```sh
cmake -S . -B Build/CMake -DCMAKE_PREFIX_PATH=/path/to/llvm -DTELOS_PREBUILD_FROM_SOURCE=ON
```

This dependency is used only to build and run the header tool. Engine modules
and packaged applications do not link against LLVM or Clang.

The tool parses each reflected header with the module's include directories and
preprocessor definitions collected from its CMake target dependency graph.
Configuration-dependent inputs produce configuration-specific registration
sources and sidecars, so multi-config generators never share generated state
between Debug and Release. The module's normal compiler still builds the
generated registration translation unit.

## Clang builtin headers

A source build receives the matching Clang resource directory from CMake. A
prebuilt tool locates it relative to its own executable (see
`BuildTools/README.md`), so the distributed tool is self-contained.

