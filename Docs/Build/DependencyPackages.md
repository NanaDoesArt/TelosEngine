# Dependency packages

Declare dependencies through `telos_resolve_dependency(<name>)`. Each declaration supplies exactly one pinned source form (a Git repository/tag or a URL archive/SHA-256), optional source build options, an optional source adapter callback, an immutable package URL and SHA-256, and the public CMake targets.

Both providers must expose every declared target with equivalent usage requirements. A package archive is a ZIP whose root contains:

- `TelosDependency.json`: compatibility manifest following `Templates/DependencyPackageManifest.schema.json`.
- `TelosDependency.cmake`: defines imported targets with the names listed in the manifest.

The archive SHA-256 is supplied by the dependency declaration and verified before extraction. It is deliberately not repeated inside the manifest: embedding an archive's own digest in that archive would create a self-referential hash.

## Producing a package

First build and stage a dependency into a clean prefix. The staged prefix must contain a relocatable `TelosDependency.cmake` that defines the declared public imported targets and references only files inside that prefix. Include the target binaries, public headers, and any runtime files required by those targets. Do not rely on build-tree paths or targets supplied by the producer's configure process.

Then invoke the generic archiver in script mode:

```sh
cmake \
  -DNAME=example \
  -DVERSION=1.2.3 \
  -DPLATFORM=Linux \
  -DARCHITECTURE=x86_64 \
  -DCONFIGURATION=Release \
  -DCOMPILER_ABI=GNU-13.2.0 \
  -DTARGETS=Example::Example \
  -DPACKAGE_ROOT=/absolute/path/to/staged-prefix \
  -DOUTPUT=/absolute/path/to/output/example-linux-x86_64.zip \
  -P Templates/PackageDependency.cmake
```

Use the actual consumer toolchain values for platform, architecture, configuration, and compiler ABI. The script writes `TelosDependency.json` into the staged prefix, creates the ZIP, and writes the archive digest to a sibling `.sha256` file. Multiple targets can be supplied as a CMake list, for example `'-DTARGETS=Example::Core;Example::Tools'`. The package configuration and every referenced file are supplied by the staging step; the archiver does not guess upstream target names or invent install rules.

The manifest identifies the dependency name and version, target platform and architecture, configuration, compiler ABI, and exported targets. The current compiler ABI identifier is `<CMAKE_CXX_COMPILER_ID>-<CMAKE_CXX_COMPILER_VERSION>`. Platform and architecture must match the consuming toolchain. Single-configuration builds accept a matching configuration or `Any`; multi-configuration generators require `Any` packages so one extracted package can serve every selected configuration.

`TELOS_DEPENDENCY_PROVIDER` accepts `SOURCE` or `PACKAGE`. When unset, developer builds select `SOURCE` and ordinary builds select `PACKAGE`. Package mode verifies the archive SHA-256, validates its manifest, and never falls back to source builds.

Packages are cached under `TELOS_DEPENDENCY_CACHE_DIR`, which defaults to the build tree. The cache key includes the package SHA-256, so corrected package contents cannot reuse an extraction from a different archive.

Source archive hashes are required as well as package hashes. The resolver verifies source archives through FetchContent's URL_HASH handling. For Git sources, `SOURCE_GIT_SUBMODULES` is a list of paths to initialize. To disable all upstream submodules, include the keyword with no values (`SOURCE_GIT_SUBMODULES` immediately followed by the next dependency argument); the resolver preserves this explicit empty selection and applies CMake policy `CMP0097` NEW during population.

`SOURCE_SETUP` is an optional source-provider hook for dependencies whose upstream source does not define the required public targets itself. The named function receives `(dependency_name, source_directory, binary_directory)` and may create adapter/interface targets; those targets are still checked against `TARGETS`. When a Git or URL source is declared, the callback runs after FetchContent has populated/configured it. For host SDKs or toolchains that are installed or bootstrapped by their owning project, `SOURCE_SETUP` may be declared without a FetchContent source; the callback then receives empty source and binary directories and owns SDK discovery. This keeps platform-specific SDK setup in the declaring project while provider selection and target validation remain generic. Package mode does not call this hook: the package must define the same public targets and usage requirements itself.

The package producer also accepts `FIND_DEPENDENCIES` for public CMake prerequisites that are not part of the exported target closure. It writes the corresponding `find_package(<name> REQUIRED)` calls into `TelosDependency.cmake` before importing the package targets. For example, a package exposing `Threads::Threads` in its public link interface declares `FIND_DEPENDENCIES Threads`. It also accepts `FIND_CONFIG_DEPENDENCIES` for prerequisites that must be located in CONFIG mode. Previously resolved package roots are added to `CMAKE_PREFIX_PATH` in resolver order, allowing a package config to require another package without relying on a system installation. `PACKAGE_CONFIG_NAME` optionally installs a conventional `<Name>Config.cmake` forwarding entry point for upstream consumers that call `find_package(<Name> CONFIG)`.

The resolver and archiver define the consumption and archive contracts; they do not yet build or publish upstream dependencies. Engine dependencies are declared through the resolver with their existing pinned source identities and source-provider setup. Package URLs and hashes are intentionally absent until each dependency has a real package built, published, and validated on every supported platform. Consequently, ordinary builds selecting the PACKAGE provider fail explicitly rather than silently falling back to source or accepting placeholder package locations.

## Engine dependency package recipes

Engine-specific package declarations live in `Engine/DependencyPackages.cmake`.
Enable them explicitly with `-DTELOS_BUILD_DEPENDENCY_PACKAGES=ON`; this adds
the package's install component without changing normal source builds or
ordinary dependency consumption.

The current recipes package the pinned mimalloc 2.1.7 static target, EASTL 3.21.23 together with its pinned EABase dependency, and spdlog 1.15.0 with its public `Threads` prerequisite. The header-only RTM 2.4.0 adapter is exported as `RTM::RTM`, and thread_pool 4.1.0 is exported as `BS_thread_pool` with `Threads::Threads` as a public prerequisite. SDL3 3.4.20 exports its static library and generated public revision header; FreeType 2.14.3 exports its static library plus generated configuration headers under the upstream-compatible `include/freetype2` prefix. RmlUi 6.3 exports its core target and requests the already-resolved FreeType package through `FIND_CONFIG_DEPENDENCIES Freetype`. BGFX 1.168.9637-616 exports the static `bgfx`, `bx`, and `bimg` target closure together, with the BGFX/BX/BIMG public headers, platform compatibility headers, and shader include scripts. Its shader compiler remains part of the checked-in BuildTools distribution rather than being duplicated in the runtime library package. Each recipe stages into its own install component; none adds install work to normal builds.

```sh
cmake -S . -B build -DTELOS_DEPENDENCY_PROVIDER=SOURCE -DTELOS_BUILD_DEPENDENCY_PACKAGES=ON
cmake --build build --target mimalloc-static --config Release
cmake --install build --component MimallocPackage --prefix /absolute/path/to/mimalloc-stage --config Release
```

Then archive the staged prefix using the actual values reported by the
configured toolchain:

```sh
cmake \\
  -DNAME=mimalloc \\
  -DVERSION=2.1.7 \\
  -DPLATFORM=Linux \\
  -DARCHITECTURE=x86_64 \\
  -DCONFIGURATION=Release \\
  -DCOMPILER_ABI=Clang-<compiler-version> \\
  -DTARGETS=mimalloc-static \\
  -DPACKAGE_ROOT=/absolute/path/to/mimalloc-stage \\
  -DOUTPUT=/absolute/path/to/output/mimalloc-linux-x86_64.zip \\
  -P Templates/PackageDependency.cmake
```

Replace the example platform, architecture, and compiler ABI with the exact
consumer toolchain values. Do not publish the generated archive or add its
URL/hash to the dependency declaration until the archive has been consumed
successfully by a clean PACKAGE-provider configure and build on that platform.

CI configures this recipe independently of the default build, builds
`mimalloc-static`, and verifies that the public header and static library
are staged on both Windows and Linux.

The BGFX package is staged into the `BGFXPackage` component. Its `bgfx` archive has private static link dependencies on `bx` and `bimg`, so all three targets are exported in one package. The staged public include tree preserves `bgfx/`, `bx/`, `bimg/`, BX's platform compatibility directory, and the `bgfx_shader.sh` / `bgfx_compute.sh` shader include files. The clean PACKAGE-provider fixture imports the package and links `bgfx`, exercising the exported target closure on Windows and Linux.

The RTM and thread-pool recipes are header-only packages. Their install components
are `RTMPackage` and `ThreadPoolPackage`. RTM stages the complete
`includes/rtm` tree and preserves the SYSTEM include property on its imported
target. The thread-pool package stages `BS_thread_pool.hpp`, exports its
C++17 requirement, and declares `Threads` as a package prerequisite.

CI installs both components into clean prefixes, configures a separate consumer
project using only the installed package entry points, and compiles a translation
unit that includes both public headers. This checks relocatable target exports,
the RTM alias, and the thread package prerequisite rather than only checking
that files were copied.


## Exporting source-built targets

Include `Templates/DependencyPackageProducer.cmake` after the dependency targets have been created, then declare the complete target closure and public header directories:

```cmake
include("${CMAKE_SOURCE_DIR}/Templates/DependencyPackageProducer.cmake")

telos_install_dependency_package(example
    VERSION 1.2.3
    COMPONENT ExamplePackage
    NAMESPACE Example::
    TARGETS example_core example_support
    INCLUDE_DIRECTORIES
        "${example_SOURCE_DIR}/include"
        "${example_SOURCE_DIR}/support/include"
    ALIASES
        Example::Example=example_core
    RUNTIME_TARGETS example_codegen
    RUNTIME_FILES "${example_SOURCE_DIR}/tools/runtime-support.dll"
)
```

The helper installs the listed real (non-alias, non-imported) library targets into one CMake export set, stages the declared include trees under the package's `include` directory by default (or under the relative `INCLUDE_DESTINATION` when supplied), and installs a relocatable `TelosDependency.cmake` entry point at the package root, with the generated target export stored under `lib/cmake/<package-id>` so CMake resolves the package prefix correctly on Windows and Unix. `COMPONENT` assigns every file and target install rule for this package to one dedicated CMake install component. Give each package a distinct component, then install that component into its own clean prefix (for example, `cmake --install build --component ExamplePackage --prefix /absolute/path/to/staged-prefix`). This preserves the upstream targets' normal relative `include` and `lib` install interfaces while keeping package contents isolated. `RUNTIME_TARGETS` separately stages real executable targets under `bin` without exporting them as link dependencies. `RUNTIME_FILES` stages explicitly named companion files (for example, a dynamically loaded tool runtime library) under `bin`; paths are resolved relative to the calling source directory and must exist at configure time. Optional `ALIASES` entries use `Imported::Name=real_target` syntax; the package config recreates those aliases and the manifest target list must include them. The target list must include the complete in-package link dependency closure: CMake's export validation rejects references to non-imported build targets outside that export set. System or separately packaged imported dependencies remain external requirements and must be made available by the consuming toolchain/package configuration.

Runtime executable targets must be non-imported executable targets and cannot also appear in `TARGETS`. Runtime companion files are copied as files, not interpreted as targets or discovered automatically. This keeps package contents explicit and lets platform-specific packaging code select only files that exist for its target platform.

The helper intentionally requires explicit public include directories. It does not copy arbitrary source trees, infer public headers, or package private build outputs. Header-only interface targets are supported; list them in `TARGETS` and declare their public include roots. After installation, run `PackageDependency.cmake` against the install prefix to add the manifest and create the archive.

This is a generic staging primitive, not an automatic packager for every upstream project: projects with generated headers, unusual runtime layouts, or external package dependencies must declare those requirements in their dependency packaging configuration. It does not change the source dependency declarations or enable package mode by itself.
