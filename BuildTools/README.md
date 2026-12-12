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
to that pull request's branch, and runs prebuilt engine validation against the newly committed
checked-in tools. CI artifacts are only the handoff between platform build jobs and the
commit job; they are not a runtime download step.

CMake uses the checked-in executable by default. In this mode it does not
include `HeaderTool/Target.cmake`, generate the HeaderTool project
`CMakeLists.txt`, or add the HeaderTool source directory to the build. If the
expected platform binary is missing, configuration fails with a distribution
error rather than silently trying to install or build LLVM/Clang.

Only engine maintainers should explicitly configure and build HeaderTool from
source:

```sh
cmake -S . -B Build/CMake -DTELOS_PREBUILD_FROM_SOURCE=ON
```

This opt-in is OFF by default. When enabled, CMake includes the HeaderTool
project descriptor and configures its source tree. A source build requires the
LLVM/Clang development package. It writes the
Release executable and its runtime files into the corresponding platform
directory. When building manually, commit those outputs to the repository
after validating them. The pull-request CI workflow performs this update
automatically for source-built distributions.

The executable's Clang builtin headers are copied into
`clang-resource/include` beside the binary. Windows runtime DLLs are copied
beside the executable as well.
