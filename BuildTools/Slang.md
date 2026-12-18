# Slang Shader Compiler

Slang is the user-facing shader authoring language of TelosEngine. Its pinned
host compiler is a build tool invoked by Engine::Shaders; it is not linked into
runtime modules.

- Version: `2026.24`
- Upstream: https://github.com/shader-slang/slang
- Linux x86-64 distribution: `slang-2026.24-linux-x86_64-glibc-2.27.tar.gz`
  - SHA-256: `4aa3dffeaa894160ea59ef0372437474b6ee835ea533cced15258a95c59892ab`
- Windows x86-64 distribution: `slang-2026.24-windows-x86_64.tar.gz`
  - SHA-256: `27d35e9fab8dff0c78b09c7f05fb43fa2351fb2232c0cefb6c48100c651d750d`

The checked-in executable is expected at
`BuildTools/<platform>/slangc[.exe]`. Its required runtime libraries are
placed in the same platform directory (or its `lib/` subdirectory on Linux).
No graphics-API-specific shader compiler or vendor shader container is part
of the host tool package.

The release archives are pinned here so the distribution workflow can verify
the exact upstream inputs. They are not downloaded during ordinary project
configuration or ordinary CI builds. The checked-in platform packages are the
default tool distribution; contributors do not need to download or extract
tools manually.

Run **Actions → Slang Shader Compiler → Run workflow** on
`Shaders-Render-RHI` when intentionally updating the compiler toolchain. The
workflow downloads the pinned Slang release, validates `slangc` and its
runtime dependencies on both host platforms, and commits the distributions
into `BuildTools`. Normal source changes do not rebuild these tools.

The legacy backend-specific shader compiler stage and proprietary binary
format have been removed. Engine::Shaders remains responsible for Slang compilation
and reflection; target translation, persistent caching, and creation of
backend-ready shader modules are being completed as part of the RHI/render
refactor.
