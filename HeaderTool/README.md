# Reflection Header Tool

`TelosReflectionHeaderTool` uses Clang's C++ frontend (LibTooling) to discover reflected declarations from the compiler's AST. It does not infer namespaces, class nesting, or declarations from source text.

## Pre-build stage

HeaderTool is a pre-build project. It declares this in `Target.cmake`:

```cmake
set(PREBUILD_STEP ON)
set(PREBUILD_EXECUTABLE "TelosReflectionHeaderTool")
```

The workspace descriptor `PreBuild.cmake` selects the project and looks for a
prebuilt executable in `Utils/`. Maintainers can stage a complete distribution
with `cmake --install <build-directory> --prefix <output-directory>`; this
packages the executable, runtime dependencies, and Clang builtin headers.

```
Utils/TelosReflectionHeaderTool[.exe]
Utils/clang-resource/include/...
```

When the executable is present it is used as-is and the HeaderTool project is
never configured, so contributing and packaging the engine does not require an
LLVM/Clang development installation. CI validates both paths by building and
testing the source tool, staging its prebuilt distribution, then configuring a
clean workspace that consumes that distribution. Delete the binary or
configure with `-DTELOS_PREBUILD_FROM_SOURCE=ON` to build the tool from source.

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
preprocessor definitions collected from its CMake target dependency graph. The
module's normal compiler still builds the generated registration translation
unit.

## Clang builtin headers

A source build receives the matching Clang resource directory from CMake. A
prebuilt tool locates it relative to its own executable (see
`Utils/README.md`), so the distributed tool is self-contained.
