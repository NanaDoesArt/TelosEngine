# Reflection Header Tool

`TelosReflectionHeaderTool` uses Clang's C++ frontend (LibTooling) to discover reflected declarations from the compiler's AST. It does not infer namespaces, class nesting, or declarations from source text.

## Build dependency

The host build requires an LLVM/Clang development package that exports `LLVMConfig.cmake` and `ClangConfig.cmake`, including the Clang LibTooling libraries. Configure CMake with the package prefix or explicit package directories when they are not in the default search path, for example:

```sh
cmake -S . -B Build/CMake -DCMAKE_PREFIX_PATH=/path/to/llvm
```

This dependency is used only to build and run the header tool. Engine modules and packaged applications do not link against LLVM or Clang.

The tool parses each reflected header with the module's include directories and preprocessor definitions collected from its CMake target dependency graph. The module's normal compiler still builds the generated registration translation unit.
