# Dependency packages

Declare dependencies through `telos_resolve_dependency(<name>)`. Each declaration supplies a pinned source repository/tag, optional source build options, an immutable package URL and SHA-256, and the public CMake targets.

Both providers must expose every declared target with equivalent usage requirements. The package archive contains a root `TelosDependency.cmake` that defines imported targets with those names.

`TELOS_DEPENDENCY_PROVIDER` accepts `SOURCE` or `PACKAGE`. When unset, developer builds select `SOURCE` and ordinary builds select `PACKAGE`. Package mode verifies SHA-256 before extraction and never falls back to source builds.

Packages are cached under `TELOS_DEPENDENCY_CACHE_DIR`, which defaults to the build tree. Published manifests follow `Templates/DependencyPackageManifest.schema.json` and record platform, architecture, configuration and compiler ABI.
