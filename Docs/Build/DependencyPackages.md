# Dependency packages

Declare dependencies through `telos_resolve_dependency(<name>)`. Each declaration supplies exactly one pinned source form (a Git repository/tag or a URL archive/SHA-256), optional source build options, an immutable package URL and SHA-256, and the public CMake targets.

Both providers must expose every declared target with equivalent usage requirements. The package archive contains a root `TelosDependency.cmake` that defines imported targets with those names.

`TELOS_DEPENDENCY_PROVIDER` accepts `SOURCE` or `PACKAGE`. When unset, developer builds select `SOURCE` and ordinary builds select `PACKAGE`. Package mode verifies SHA-256 before extraction and never falls back to source builds.

Packages are cached under `TELOS_DEPENDENCY_CACHE_DIR`, which defaults to the build tree. The cache key includes the package SHA-256, so publishing a corrected package for the same dependency version cannot reuse an extraction from different package contents. Published manifests follow `Templates/DependencyPackageManifest.schema.json` and record platform, architecture, configuration and compiler ABI.


Source archive hashes are required as well as package hashes. This is important for upstream releases distributed as source tarballs; source archives are not assumed to be immutable merely because their URL contains a version. The resolver verifies the source archive through FetchContent's URL_HASH handling.

The current resolver is the consumption contract, not yet a complete package publisher. Existing engine dependencies remain on their current declarations until matching packages have been built, published, and validated on each supported platform. Do not switch ordinary builds to package mode with placeholder URLs or hashes.
