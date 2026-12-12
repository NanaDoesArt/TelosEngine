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
    TelosReflectionHeaderTool.exe
    clang-resource/include/...
    *.dll
  Linux-x86_64/
    TelosReflectionHeaderTool
    lib/*.so
    clang-resource/include/...
```

The platform directory is selected from CMake's system name and processor.
The Release executable and all files needed to run it are committed here.
When HeaderTool source or packaging changes in a same-repository pull request,
CI builds and tests both platform distributions, commits the resulting files
to that pull request's branch, and runs prebuilt engine validation against the
newly committed tools. CI artifacts are only the handoff between platform
build jobs and the commit job; they are not a runtime download step.

CMake uses the checked-in executable by default. In this mode it does not
include `HeaderTool/Target.cmake`, generate the HeaderTool project
`CMakeLists.txt`, or add the HeaderTool source directory to the build. If the
expected platform binary is missing, configuration fails with a distribution
error rather than silently trying to install or build LLVM/Clang.

## Engine developer tooling

Engine developers and maintainers enable the complete developer toolchain
explicitly:

```sh
cmake -S . -B Intermediate/Build/engine-developer -DTELOS_ENGINE_DEVELOPER=ON
cmake --build Intermediate/Build/engine-developer --target TelosEngineDeveloper --config Release
```

The option is OFF by default. When enabled, CMake configures HeaderTool from
source, exposes the stable `TelosEngineDeveloper` aggregate target, and configures only the host-tool workspace, without downloading or configuring
runtime engine dependencies. Configure the normal engine workspace separately
when you want to compile the engine itself. The aggregate currently
builds `TelosReflectionHeaderTool`; additional engine-maintained host tools
can be added behind this same entry point. Regular engine builds remain
unchanged when developer mode is OFF.

Building HeaderTool from source requires LLVM 19.1.7 / Clang development
files: LLVM and Clang CMake package files, Clang LibTooling libraries, a
matching Clang executable, and its resource headers.

- **Windows:** CMake automatically downloads and caches the pinned LLVM/Clang
  development archive (approximately 1 GB) when it is not already installed.
  This can be disabled with `-DTELOS_AUTO_DOWNLOAD_LLVM=OFF`; in that case,
  provide `-DTELOS_LLVM_ROOT=<installation-prefix>`.
- **Linux:** Install the matching development packages before configuring.
  For Ubuntu 24.04 with LLVM 19, install `llvm-19-dev`, `libclang-19-dev`,
  `libclang-cpp19-dev`, and `clang-19`. If LLVM is installed outside the
  standard package paths, set `TELOS_LLVM_ROOT` to its installation prefix.

The source build writes the Release executable and its runtime files into the
corresponding platform directory. Validate and commit those outputs when
building manually. The pull-request CI workflow updates the distributions
automatically for source-built changes.

The executable's Clang builtin headers are copied into
`clang-resource/include` beside the binary. Windows runtime DLLs are copied
beside the executable as well.
