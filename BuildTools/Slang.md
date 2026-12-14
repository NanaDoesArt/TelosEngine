# Slang Shader Compiler

TelosEngine pins the Slang compiler as a host build tool. The compiler is
required when a project invokes the engine's Slang shader compilation
functions; it is not linked into runtime modules.

- Version: `2026.24`
- Upstream: https://github.com/shader-slang/slang
- Linux x86-64 distribution: `slang-2026.24-linux-x86_64-glibc-2.27.tar.gz`
  - SHA-256: `4aa3dffeaa894160ea59ef0372437474b6ee835ea533cced15258a95c59892ab`
- Windows x86-64 distribution: `slang-2026.24-windows-x86_64.tar.gz`
  - SHA-256: `27d35e9fab8dff0c78b09c7f05fb43fa2351fb2232c0cefb6c48100c651d750d`

The checked-in executable is expected at
`BuildTools/<platform>/slangc[.exe]`. Its required runtime libraries must be
placed beside it in the same platform directory.

The release archives are pinned here so distribution automation can verify
the exact upstream inputs. They are not downloaded during ordinary project
configuration. A platform distribution must be committed to BuildTools before
that platform can compile Slang shaders.

The first compilation target is SPIR-V. This is a backend-neutral compiler
intermediate, not a runtime shader package. In particular, raw SPIR-V must not
be passed to BGFX's `bgfx::createShader`; the BGFX adapter still needs to
produce BGFX's binary container and reflection metadata.
