# HeaderTool

`HeaderTool` uses Clang's C++ frontend (LibTooling) to discover reflected
declarations from the compiler's AST. It does not infer namespaces, class
nesting, or declarations from source text.

## Build-tool project

HeaderTool is a developer-only build-tool project. Its `Target.cmake` uses the
same project descriptor contract as runtime projects, with build-tool-specific
stage and capability fields:

```cmake
set(PROJECT_KIND "BUILD_TOOL")
set(TARGET_TYPE "EXECUTABLE")
set(DEVELOPER_ONLY ON)
set(BUILD_STAGE "PRE_BUILD")
set(BUILD_TOOL_CAPABILITY "REFLECTION")
```

The source executable is discovered through the normal
`Source/<Module>/Build.cmake` convention. Its module build file declares
`MODULE_KIND BUILD_TOOL` and builds `HeaderTool/Source/HeaderTool/Private/Main.cpp`.
Build-tool sources are not runtime modules: they do not receive module
reflection boilerplate, enter the boot graph, or get packaged as runtime
projects.

HeaderTool deliberately owns a standalone `main()`. It runs as a separate
host process while CMake generates reflected registrations for engine modules.
It must not depend on `Engine::Launch`, `REngine`, `RObject`, or other
reflection-dependent runtime modules: doing so would make the reflection
bootstrap tool depend on code that cannot be built until that same tool has
generated its registrations.

## Build and test

Ordinary engine configurations consume the checked-in executable from:

```
BuildTools/<system>-<processor>/HeaderTool[.exe]
```

The platform directory is selected from CMake's host system name and
processor. The Release executable and all files needed to run it are committed
to the repository. Engine developers can enable the source project with
`-DTELOS_ENGINE_DEVELOPER=ON`.

For fast iteration on HeaderTool itself, use the build-tools-only workspace
mode. It discovers build-tool descriptors but does not configure runtime
projects or their third-party dependencies:

```sh
cmake -S . -B Build/HeaderTool \
  -DTELOS_ENGINE_DEVELOPER=ON \
  -DTELOS_BUILD_TOOLS_ONLY=ON \
  -DTELOS_LLVM_ROOT=/path/to/llvm
cmake --build Build/HeaderTool --target HeaderTool --config Release
ctest --test-dir Build/HeaderTool -R "^ReflectionHeaderTool" --output-on-failure
```

This path does not configure or build Game, runtime engine modules, SDL,
RmlUi, LLGL, or NRI.

## Source build dependency

A source build requires LLVM 19.1.7 / Clang development files, including
`LLVMConfig.cmake`, `ClangConfig.cmake`, Clang LibTooling libraries, a
matching Clang executable, and the resource headers. Windows can download the
pinned development archive automatically; Linux developers must install the
matching LLVM/Clang development packages. The build-tools-only mode needs only
the LLVM/Clang development dependencies and the normal C++ build toolchain.
A full workspace configure additionally configures runtime dependencies; see
`BuildTools/README.md` for the full workspace package details.

If LLVM is installed outside the standard package paths, configure with its
installation prefix:

```sh
cmake -S . -B Build/CMake \
  -DTELOS_ENGINE_DEVELOPER=ON \
  -DTELOS_LLVM_ROOT=/path/to/llvm
cmake --build Build/CMake --target HeaderTool --config Release
```

LLVM and Clang are build dependencies of HeaderTool only. Engine modules and
packaged applications do not link against these libraries.

The tool parses each reflected header with the module's include directories
and preprocessor definitions collected from its CMake target dependency graph.
Configuration-dependent inputs produce configuration-specific registration
sources and sidecars, so multi-config generators never share generated state
between Debug and Release. The module's normal compiler still builds the
generated registration translation unit.

## Clang builtin headers

Developer source builds receive the matching Clang resource directory from
their installed LLVM/Clang toolchain. Prebuilt distributions do not include
Clang's resource headers. For AST discovery, HeaderTool defines
`RTM_NO_INTRINSICS` only in its temporary Clang translation units, avoiding
RTM's architecture-specific SIMD intrinsic headers. This does not change the
engine's normal compilation settings: runtime and module builds retain their
target's regular RTM SIMD configuration. CMake still supplies the host C++
standard-library include paths used by the parser.
