# Dependency delivery

Telos has one dependency declaration and one generic resolver. The resolver chooses
the delivery format; it does not create separate dependency graphs or declarations.

## Default mode and Rider configuration

Normal project builds use verified prebuilt binary packages by default. The standard
CMake presets (`win-debug`, `win-release`, `unix-debug`, and `unix-release`) explicitly
set `TELOS_ENGINE_DEVELOPER=OFF` and leave the provider override empty. The resolver
therefore selects the PACKAGE provider and reads `Dependencies.lock.json`.

In Rider, use the ordinary platform/configuration preset for day-to-day work. No
additional CMake profiles or manual provider options are needed.

To switch to engine development, select the matching `(Engine Developer)` preset.
That preset changes only `TELOS_ENGINE_DEVELOPER` to `ON`; the resolver then selects
the SOURCE provider and builds the developer-only build tools from source as well.
Switch back to the ordinary preset to return to prebuilt packages. Each preset has
its own build directory, so the two modes do not reuse incompatible CMake caches.

`TELOS_DEPENDENCY_PROVIDER` is a low-level override retained for controlled CI
workflows that need to test a provider independently of engine-developer mode.
Ordinary Rider configurations should leave it empty and should use
`TELOS_ENGINE_DEVELOPER` as the only developer-mode switch.

## Dependency declarations and packages

Every dependency is declared once in `Engine/Dependencies.cmake`. The declaration
contains its version, source identity, source adapter (when required), and public
CMake targets. A package lock entry supplies the published archive URL and SHA-256
for a particular platform, architecture, compiler ABI, and configuration.

Package archives contain a relocatable `TelosDependency.cmake` entry point and a
`TelosDependency.json` compatibility manifest. The resolver verifies the archive
digest, package identity, toolchain compatibility, configuration, and required
public targets before exposing them to the project. On Windows, package downloads are cached per user under
`%LOCALAPPDATA%/TelosEngine/Dependencies/<24-character SHA-256 prefix>`, outside
the checkout and build tree. This keeps package include paths short regardless of
where the repository is cloned and lets separate configurations share immutable
packages. Other platforms keep the cache under the build tree in
`_t/<24-character SHA-256 prefix>`. The complete archive hash is still verified
and recorded in every cache entry. Windows configurations inspect every archive
member before extraction and reject any resulting path longer than 240 characters,
leaving headroom below the legacy path limit. Cache access is locked per package
so concurrent CMake configurations cannot race while downloading or extracting.

Packages are published by `.github/workflows/dependency-packages.yml`. It builds the
dependencies from their pinned sources for Release and Debug, stages each package,
archives it, and tests a clean PACKAGE-provider `Game` build on each supported
runner. The workflow publishes immutable release assets and commits the generated
`Dependencies.lock.json` to the branch. The lock file is generated data; do not edit
package URLs or hashes in dependency declarations.

RTM and thread_pool are header-only and are published as portable packages. Other
packages record their platform, architecture, and compiler ABI. MSVC compatibility
uses the compiler major/minor family (for example, 19.44) rather than the servicing
build number, so compatible servicing updates do not require duplicate archives.
Other compiler families remain exact-match until their compatibility rules are
defined. The dependency packages are built without MSVC whole-program optimization
(/GL or /LTCG), which has stricter compiler-version matching requirements. A normal
build fails with a toolchain-specific compatibility message when the lock has no
matching package; it never silently compiles a dependency from source.

EABase is a source dependency in developer builds and is bundled with EASTL in the
binary distribution. This preserves the upstream build dependency without forcing
consumers to download or resolve a second archive.

For command-line builds, the same single switch applies: configure with
`-DTELOS_ENGINE_DEVELOPER=ON` to use pinned dependency sources and build
developer-only tools. Leave it OFF (the default) to consume published packages.
