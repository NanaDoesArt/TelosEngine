# Dependency packages

Declare dependencies through `telos_resolve_dependency(<name>)`. Each declaration supplies exactly one pinned source form (a Git repository/tag or a URL archive/SHA-256), optional source build options, an immutable package URL and SHA-256, and the public CMake targets.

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

Source archive hashes are required as well as package hashes. The resolver verifies source archives through FetchContent's URL_HASH handling.

The resolver and archiver define the consumption and archive contracts; they do not yet build or publish upstream dependencies. Existing engine dependencies remain on their current declarations until matching packages have been built, published, and validated on every supported platform. Do not switch ordinary builds to placeholder package URLs or hashes.
