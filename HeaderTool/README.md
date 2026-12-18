# HeaderTool

`HeaderTool` uses Clang's C++ frontend (LibTooling) to discover
reflected declarations from the compiler's AST. It does not infer namespaces,
class nesting, or declarations from source text.

## Host-tool project

HeaderTool is a developer-only host-tool project. Its descriptor declares
only its project kind and developer visibility:

```cmake
set(DEVELOPER_ONLY ON)
set(PROJECT_KIND "HOST_TOOL")
```

The executable target name is derived from the project folder (`HeaderTool`);
there is no independently configurable executable name.

The workspace discovers the host-tool project from its `Target.cmake` descriptor
and looks for the project-named executable in `BuildTools/`:

```
BuildTools/<system>-<processor>/HeaderTool[.exe]
```

The `DEVELOPER_ONLY ON` project property prevents the HeaderTool source
project from being added to ordinary engine configurations. Those builds use
the checked-in executable. Engine developers lift that restriction in the
normal workspace with `-DTELOS_ENGINE_DEVELOPER=ON`; the ordinary
`HeaderTool` target is then available. The host-tool source is
discovered through the same `Source/*/Build.cmake` path as every other
project. Its `Build.cmake` declares `MODULE_KIND HOST_TOOL` and builds the
executable from `Private/Main.cpp`. Host-tool sources use the standard
project/module discovery path but do not receive runtime-module boilerplate,
enter the boot graph, or get packaged as runtime projects.

The executable runs as a separate build process when CMake generates reflection
sources. It has no engine application, `Launch`, `REngine`, or `RObject`
dependency and never joins the runtime engine loop. Clang parses the source
headers directly; the generated registration code is then compiled by the
normal runtime module targets.

For building or testing HeaderTool by itself, use the host-tools-only workspace
mode. It discovers the normal project descriptor but stops before adding any
runtime projects or configuring their third-party dependencies:

```sh
cmake -S . -B Build/HeaderTool \
  -DTELOS_ENGINE_DEVELOPER=ON \
  -DTELOS_HOST_TOOLS_ONLY=ON \
  -DTELOS_LLVM_ROOT=/path/to/llvm
cmake --build Build/HeaderTool --target HeaderTool --config Release
ctest --test-dir Build/HeaderTool -R "^ReflectionHeaderTool" --output-on-failure
```

This is the intended fast iteration path for HeaderTool changes. It does not
configure or build Game, runtime engine modules, SDL, RmlUi, LLGL, or NRI.

## Source build dependency

A source build requires LLVM 19.1.7 / Clang development files, including
`LLVMConfig.cmake`, `ClangConfig.cmake`, Clang LibTooling libraries, a
matching Clang executable, and the resource headers. Windows can download the
pinned development archive automatically; Linux developers must install the
matching LLVM/Clang development packages. The host-tools-only mode above needs only the LLVM/Clang development
dependencies and the normal C++ build toolchain. A full workspace configure
without `TELOS_HOST_TOOLS_ONLY` additionally configures runtime dependencies;
see `BuildTools/README.md` for the full workspace package details.

If LLVM is installed outside the standard package paths, configure with its
installation prefix:

```sh
cmake -S . -B Build/CMake \
  -DTELOS_ENGINE_DEVELOPER=ON \
  -DTELOS_LLVM_ROOT=/path/to/llvm
cmake --build Build/CMake \
  --target HeaderTool --config Release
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

Developer source builds receive the matching Clang resource directory from
their installed LLVM/Clang toolchain through CMake. Prebuilt distributions do
not include Clang's resource headers. For AST discovery, HeaderTool defines
`RTM_NO_INTRINSICS` only in its temporary Clang translation units, avoiding
RTM's architecture-specific SIMD intrinsic headers. This does not change the
engine's normal compilation settings: runtime and module builds retain their
target's regular RTM SIMD configuration. CMake still supplies the host C++
standard-library include paths used by the parser.
