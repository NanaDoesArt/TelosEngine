# BuildTools

This is the checked-in release-output directory for engine-maintained host
build tools. The engine repository owns these binaries and their runtime
dependencies. Engine users receive the matching tool when they clone the
repository; they do not download CI artifacts, build HeaderTool, or install
LLVM/Clang.

## Reflection Header Tool

Each supported host platform has one flat platform directory:

```
BuildTools/
  Windows-AMD64/
    HeaderTool.exe
    clang-resource/include/...
    *.dll
  Linux-x86_64/
    HeaderTool
    lib/*.so
    clang-resource/include/...
```

The platform directory is selected from CMake's system name and processor.
The Release executable and all files needed to run it are committed here. The
engine invokes these executables only as build-time host processes; they are
not runtime engine modules or application-loop participants.
When HeaderTool source or packaging changes in a same-repository pull request,
CI builds and tests both platform distributions, commits the resulting files
to that pull request's branch, and runs prebuilt engine validation against the
newly committed tools. CI artifacts are only the handoff between platform
build jobs and the commit job; they are not a runtime download step.

CMake always reads each project's `Target.cmake` descriptor. The HeaderTool
descriptor marks its source project `DEVELOPER_ONLY`; ordinary engine
configurations do not generate or add that source project. They use the
checked-in executable instead. If the expected platform binary is missing,
configuration fails with a distribution error rather than silently trying to
build LLVM/Clang-dependent tooling.

## Engine developer tooling

Engine developers and maintainers can lift this restriction with one
workspace option:

```sh
cmake -S . -B Build/CMake -DTELOS_ENGINE_DEVELOPER=ON
cmake --build Build/CMake --target HeaderTool --config Release
```

The option is OFF by default. When enabled, projects marked
`DEVELOPER_ONLY ON` in their own `Target.cmake` are added to the normal
workspace and expose their ordinary CMake targets. The HeaderTool is one such
project. No special aggregate target or separate host-tools workspace is
required. The regular engine projects remain part of the same configuration.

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

The source build writes the Release executable and its runtime files into the
corresponding platform directory. Validate and commit those outputs when
building manually. The pull-request CI workflow updates the distributions
automatically for source-built changes.

The executable's Clang builtin headers are copied into
`clang-resource/include` beside the binary. Windows runtime DLLs are copied
beside the executable as well.
