# Dependency packages

Declare dependencies through `telos_resolve_dependency(<name>)`. Each declaration supplies exactly one pinned source form (a Git repository/tag or a URL archive/SHA-256), optional source build options, an immutable package URL and SHA-256, and the public CMake targets.

Both providers must expose every declared target with equivalent usage requirements. A package archive contains these two files at its root:

- `TelosDependency.json`: compatibility manifest following `Templates/DependencyPackageManifest.schema.json`.
- `TelosDependency.cmake`: defines imported targets with the names listed in the manifest.

The archive SHA-256 is supplied by the dependency declaration and verified before extraction. It is deliberately not repeated inside the manifest: embedding an archive's own digest in that archive would create a self-referential hash.

The manifest identifies the dependency name and version, target platform and architecture, configuration, compiler ABI, and exported targets. The current compiler ABI identifier is `<CMAKE_CXX_COMPILER_ID>-<CMAKE_CXX_COMPILER_VERSION>`. Platform and architecture must match the consuming toolchain. Single-configuration builds accept a matching configuration or `Any`; multi-configuration generators require `Any` packages so one extracted package can serve every selected configuration.

`TELOS_DEPENDENCY_PROVIDER` accepts `SOURCE` or `PACKAGE`. When unset, developer builds select `SOURCE` and ordinary builds select `PACKAGE`. Package mode verifies the archive SHA-256, validates its manifest, and never falls back to source builds.

Packages are cached under `TELOS_DEPENDENCY_CACHE_DIR`, which defaults to the build tree. The cache key includes the package SHA-256, so corrected package contents cannot reuse an extraction from a different archive.

Source archive hashes are required as well as package hashes. The resolver verifies source archives through FetchContent's URL_HASH handling.

The resolver is the consumption contract; it does not yet publish packages. Existing engine dependencies remain on their current declarations until matching packages have been built, published, and validated on every supported platform. Do not switch ordinary builds to placeholder package URLs or hashes.
