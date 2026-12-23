# BuildTools

This is the checked-in release-output directory for engine-maintained build
tools. The engine repository owns these binaries and their runtime
dependencies. Engine users receive the matching tool when they clone the
repository; they do not download CI artifacts, build HeaderTool, or install
LLVM/Clang.

## Slang Shader Compiler

The engine's shader authoring language is Slang. Its pinned host compiler distribution is documented in [`Slang.md`](Slang.md) and is expected in `BuildTools/<platform>/` as `slangc` / `slangc.exe`. Engine::Shaders invokes Slang and collects reflection; backend target translation and shader-module creation are part of the ongoing render refactor. The checked-in platform package contains `slangc[.exe]` and its runtime libraries. The `Slang Shader Compiler` GitHub Actions workflow validates the hash-pinned upstream distribution and commits it to the active branch.

## Reflection Header Tool

Each supported target platform has one platform directory:

```
BuildTools/
  Windows-AMD64/
    HeaderTool.exe
    slangc.exe
    *.dll
  Linux-x86_64/
    HeaderTool
    slangc
    lib/*.so
```

The platform directory is selected from CMake's host system name and processor.
The Release executable and all files needed to run it are committed here. The
engine invokes these executables only as build-time processes; they are
not runtime engine modules or application-loop participants.
When HeaderTool source or packaging changes in a same-repository pull request,
CI builds and tests both platform distributions, commits the resulting files
to that pull request's branch, and runs prebuilt engine validation against the
newly committed tools. CI artifacts are only the handoff between platform
build jobs and the commit job; they are not a runtime download step.

CMake always discovers projects through their `Target.cmake` descriptors. A
build-tool project declares `PROJECT_KIND BUILD_TOOL`, its `BUILD_STAGE`, and
`DEVELOPER_ONLY ON`. In ordinary engine configurations, CMake does not add or
configure that source project; it must resolve the checked-in executable from
`BuildTools/<platform>/` (with a flat-directory fallback). A missing required executable
is a distribution error and configuration fails rather than silently trying
to build LLVM/Clang-dependent source. Optional capability tools are required
only when a project declares work that uses that capability.

## Engine developer tooling

Engine developers and maintainers can lift this restriction with one
workspace option:

```sh
cmake -S . -B Build/CMake -DTELOS_ENGINE_DEVELOPER=ON
cmake --build Build/CMake --target HeaderTool --config Release
```

The option is OFF by default. When enabled, developer-only build-tool projects
are configured through the same project and module discovery path as runtime
projects. Their executable targets are visible in the IDE and their source
build outputs are placed in `BuildTools/<platform>/`. Runtime projects remain
part of the same workspace configuration. A build tool's `BUILD_STAGE` assigns
when its registered operations participate in the build; tools in the same
stage are sequenced deterministically, while operations belonging to one tool
can retain their own incremental parallelism.

For a one-command configuration switch, the repository also provides
`*-developer-*` CMake presets. For example, on Linux/macOS:

```sh
cmake --preset unix-developer-debug
cmake --build --preset unix-developer-debug --target HeaderTool
```

Use the matching ordinary preset (for example, `unix-debug`) to reconfigure
with developer mode OFF. Presets use separate build directories, so switching
between them does not silently reuse a cache configured for the other mode.
The equivalent Windows presets are `win-developer-debug` and
`win-developer-release`.

Building HeaderTool from source requires LLVM 19.1.7 / Clang development
files: LLVM and Clang CMake package files, Clang LibTooling libraries, a
matching Clang executable, and its resource headers.

- **Windows:** CMake automatically downloads and caches the pinned LLVM/Clang
  development archive (approximately 1 GB) when it is not already installed.
  This can be disabled with `-DTELOS_AUTO_DOWNLOAD_LLVM=OFF`; in that case,
  provide `-DTELOS_LLVM_ROOT=<installation-prefix>`.
- **Linux:** Install the matching development packages before configuring.
  For Ubuntu 24.04 with LLVM 19, install `llvm-19-dev`, `libclang-19-dev`,
  `libclang-cpp19-dev`, and `clang-19`. Because developer mode configures
  the regular engine workspace too, also install the engine's normal Linux
  desktop dependencies (X11/Wayland development headers and ALSA headers).
  If LLVM is installed outside the standard package paths, set
  `TELOS_LLVM_ROOT` to its installation prefix.

The generic project template places each build-tool executable in the
corresponding platform directory. Multi-configuration Debug builds use a
`DEBUG/` subdirectory; the Release distribution remains at the platform root.
Tool-specific packaging steps place any additional runtime files beside it. Validate and commit those outputs when
building manually. The pull-request CI workflow updates the distributions
automatically for source-built changes.

Prebuilt HeaderTool distributions do not include Clang's resource
headers. Its temporary AST parses define `RTM_NO_INTRINSICS` so RTM's
architecture-specific SIMD intrinsic headers are not needed for reflection.
This setting is confined to reflection parsing; normal engine builds retain
their target's SIMD configuration. CMake supplies the host C++ standard-library
include paths, while developer source builds can use the matching Clang resource
directory from the installed LLVM/Clang toolchain. Windows runtime DLLs are
copied beside the executable as well.

## Shader Cooker

ShaderCooker is an optional developer build tool. It does not contain a shader
compiler or a second discovery implementation: it links Engine::Shaders and
calls the module's project-cooking API. Its engine-module dependency closure is
staged beside the executable under BuildTools/<platform>/. The cooker is never
copied into runtime project outputs.

Projects place Slang sources under:

```text
<Project>/
  Content/
    Shaders/
      Materials/
        Default.slang
```

No per-shader manifest is maintained. Engine::Shaders recursively discovers
`.slang` files and asks Slang for the `[shader("vertex")]`,
`[shader("fragment")]`, and `[shader("compute")]` entry points declared by
each source. It compiles every discovered entry point for the backends selected
by the project's `SHADER_BACKENDS` property in `Target.cmake`. The default
set is Vulkan, Direct3D11, Direct3D12, and desktop OpenGL.

The generated catalog and cooked binaries are written under:

`Build/Binaries/<config>/<Project>/Assets/Shaders/`

Catalog paths are relative to that directory, so the project output can be
relocated without rewriting the catalog. The project-wide cook runs in
`PRE_BUILD`; CMake tracks source additions, removals, and Slang import
dependencies incrementally.

The prebuilt cooker distribution is optional until a platform package is
published. A project without a `Content/Shaders` directory does not require it.
When a project contains Slang files, normal builds require the prebuilt tool; engine
developers can build it from source with `TELOS_ENGINE_DEVELOPER=ON` using a
full workspace configuration. `TELOS_BUILD_TOOLS_ONLY=ON` continues to
support standalone tools such as HeaderTool and skips tools that link runtime
engine modules.
