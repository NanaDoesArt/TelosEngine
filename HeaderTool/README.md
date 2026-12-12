# Reflection Header Tool

`TelosReflectionHeaderTool` uses Clang's C++ frontend (LibTooling) to discover reflected declarations from the compiler's AST. It does not infer namespaces, class nesting, or declarations from source text.

## Pre-build stage

HeaderTool is a pre-build project. It declares this in `Target.cmake`:

```cmake
set(PREBUILD_STEP ON)
set(PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")
```

The workspace descriptor `PreBuild.cmake` selects the project and looks for a
prebuilt executable in `Utils/`:

```
Utils/TelosReflectionHeaderTool[.exe]
Utils/clang-resource/include/...
```

When the executable and its matching `clang-resource/include` directory are
present it is used as-is and the HeaderTool project is never configured, so
ordinary contributors do not need an LLVM/Clang development installation.
Platform packages are produced by the reflection workflow and published as
downloadable CI artifacts; extract the matching package under
`Utils/<system>-<processor>/`. Delete the package or configure with
`-DTELOS_PREBUILD_FROM_SOURCE=ON` to build the tool from source instead.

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
`Utils/README.md`), so the distributed tool is self-contained.


CI packages the prebuilt HeaderTool for Windows x64 and Linux x86-64, including
Clang resource headers and the non-system runtime libraries needed to run the
tool. These archives are validated by configuring a clean workspace that uses
the packaged executable rather than compiling HeaderTool from source.
