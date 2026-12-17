# Dependency delivery

Telos has one dependency declaration and one generic resolver. The resolver chooses
the delivery format; it does not create separate dependency graphs or declarations.

Normal engine/project builds use verified prebuilt binary packages. Engine-developer
builds use the same pinned source declarations through CMake FetchContent:

- With TELOS_ENGINE_DEVELOPER disabled (the normal preset), the resolver reads
  Dependencies.lock.json and downloads a compatible package archive.
- With TELOS_ENGINE_DEVELOPER enabled, the resolver fetches the pinned upstream
  source and configures it using the dependency's declared build options.
- TELOS_DEPENDENCY_PROVIDER can explicitly select SOURCE or PACKAGE for CI and
  controlled build environments. It does not change the dependency declarations.

Every dependency is declared once in Engine/Dependencies.cmake. The declaration
contains its version, source identity, source adapter (when required), and public
CMake targets. A package lock entry supplies the published archive URL and SHA-256
for a particular platform, architecture, compiler ABI, and configuration.

Package archives contain a relocatable TelosDependency.cmake entry point and a
TelosDependency.json compatibility manifest. The resolver verifies the archive
digest, package identity, toolchain compatibility, configuration, and required
public targets before exposing them to the project. Package downloads are cached
under the build tree in _telos/dependencies.

Packages are published by .github/workflows/dependency-packages.yml. It builds the
dependencies from their pinned sources for Release and Debug, stages each package,
archives it, and tests a clean default PACKAGE-provider Game build on each supported
runner. The workflow publishes immutable release assets and commits the generated
Dependencies.lock.json to the branch. The lock file is generated data; do not edit
package URLs or hashes in dependency declarations.

RTM and thread_pool are header-only and are published as portable packages. Other
packages record the exact platform, architecture, and compiler ABI used to build
their libraries. A normal build fails with a toolchain-specific compatibility
message when the lock has no matching package; it never silently compiles a
dependency from source.

EABase is a source dependency in developer builds and is bundled with EASTL in the
binary distribution. This preserves the upstream build dependency without forcing
consumers to download or resolve a second archive.

To explicitly build dependencies from source, configure with
`-DTELOS_ENGINE_DEVELOPER=ON` or `-DTELOS_DEPENDENCY_PROVIDER=SOURCE`. Ordinary
projects should leave both settings unset.