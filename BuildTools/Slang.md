# Slang Shader Compiler

TelosEngine pins the Slang compiler as a host build tool. The compiler is
invoked by the Engine-owned C++ shader compilation pipeline; it is not linked into runtime modules.

- Version: `2026.24`
- Upstream: https://github.com/shader-slang/slang
- Linux x86-64 distribution: `slang-2026.24-linux-x86_64-glibc-2.27.tar.gz`
  - SHA-256: `4aa3dffeaa894160ea59ef0372437474b6ee835ea533cced15258a95c59892ab`
- Windows x86-64 distribution: `slang-2026.24-windows-x86_64.tar.gz`
  - SHA-256: `27d35e9fab8dff0c78b09c7f05fb43fa2351fb2232c0cefb6c48100c651d750d`

The checked-in executable is expected at
`BuildTools/<platform>/slangc[.exe]`. Its required runtime libraries must be
placed beside it in the same platform directory. BGFX `shaderc[.exe]` is
packaged in that directory as well. `FShaderCompiler` discovers both tools
relative to the running executable or working directory; explicit paths are
only needed for overrides.

The release archives are pinned here so the one-time distribution workflow can
verify the exact upstream inputs. They are not downloaded during ordinary
project configuration or ordinary CI builds. The checked-in platform packages
are the default tool distribution; contributors do not need to download or
extract tools manually.

Run **Actions → Shader Build Tools → Run workflow** on `Render-RHI` only when
intentionally updating the compiler toolchain. That workflow downloads the
pinned Slang release, builds BGFX `shaderc` from the exact BGFX source archive
pinned by `Engine/Dependencies.cmake`, runs a Slang-to-BGFX shader smoke test
on each platform, and commits the resulting executables and runtime libraries
into `BuildTools`. Normal source changes do not rebuild these tools.

The Engine currently asks `slangc` to emit GLSL (`glsl_450`) for each selected
entry point. BGFX `shaderc --raw` then compiles that GLSL for the selected BGFX
platform/profile and emits the BGFX shader binary consumed by `bgfx::createShader`.
The `shaderc` executable is built from the same pinned BGFX dependency revision used by the engine and is distributed beside Slang in the checked-in platform BuildTools package. Keeping this build tied to the engine's exact BGFX revision avoids relying on third-party prebuilt tools whose shader-binary compatibility may differ.
