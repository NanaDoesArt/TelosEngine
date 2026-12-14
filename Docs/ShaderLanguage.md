# Shader Language

Slang is the shader authoring language of TelosEngine.

This is a user-facing engine contract, not a statement about which compiler or graphics backend happens to implement rendering. Engine shaders and project-authored custom shaders use Slang source. Project authors should not need to write BGFX shader source or maintain a separate shader for each RHI backend.

## Authoring contract

- Shader source is stored as `.slang` files.
- Shader entry points use Slang/HLSL-style declarations and semantics.
- The engine owns compilation, target selection, shader reflection, and runtime packaging.
- Runtime rendering code consumes compiled shader programs through RHI. It does not compile source or depend on Slang compiler types.
- Backend-specific binaries and metadata are derived build outputs. They are not the source assets users author or edit.
- A project should be able to build its shaders through the same engine-managed asset/build pipeline as engine shaders.

## Example source

A simple vertex/fragment pair can be authored as ordinary Slang:

```slang
struct VertexInput
{
    float3 Position : POSITION;
    float4 Color : COLOR0;
};

struct VertexOutput
{
    float4 Position : SV_Position;
    float4 Color : COLOR0;
};

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    output.Position = float4(input.Position, 1.0);
    output.Color = input.Color;
    return output;
}

[shader("fragment")]
float4 PSMain(VertexOutput input) : SV_Target0
{
    return input.Color;
}
```

The example illustrates the authoring language and entry-point style. It is not yet a promise that this exact source can be loaded by the current BGFX runtime; the BGFX compilation/package adapter is still being validated.

## Compiler and RHI boundary

The shader pipeline is responsible for turning Slang source into a backend-ready shader package. That package includes whatever code and reflection/binding metadata the selected backend requires.

The RHI receives backend-ready shader data and creates a shader program. It must not expose Slang compiler objects, BGFX shader handles, or BGFX's source dialect in its public API.

The intended flow is:

```text
Project / Engine .slang source
          |
          v
Engine shader build pipeline
          |
          +--> Slang compilation and reflection
          |
          +--> RHI backend adapter and packaging
          |
          v
Backend-ready shader package
          |
          v
RHI shader program
```

The engine owns the compiler integration and backend adapters. Slang remains the stable authoring contract even if a backend requires an intermediate representation or a backend-specific packaging step.

## CMake integration

The workspace loads `Templates/ShaderCompilation.cmake` globally. Project CMake can call `telos_compile_slang_shader` for an entry point:

```cmake
telos_compile_slang_shader(
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Basic.slang"
    ENTRY_POINT VSMain
    STAGE vertex
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Shaders/Basic.vs.spv"
)
```

The helper emits one SPIR-V intermediate per entry point and tracks both the source file and compiler executable as build dependencies. It supports vertex, fragment, and compute stages, plus include directories and preprocessor definitions. The host compiler is resolved from `BuildTools/<platform>/slangc[.exe]`; ordinary configuration does not download tools. The pinned compiler archive inputs and checksums are recorded in [`BuildTools/Slang.md`](../BuildTools/Slang.md).

## Current implementation status

The RHI currently accepts compiled vertex and fragment shader bytecode. The BGFX implementation passes those byte arrays to `bgfx::createShader`, which means they must already be valid BGFX shader binaries. It does not accept arbitrary GLSL, SPIR-V, DXIL, or Slang output as-is.

BGFX's `shaderc` consumes BGFX's shader dialect and emits BGFX-specific shader binaries with metadata. Its HLSL profiles describe output targets; they do not make `shaderc` a general HLSL source compiler. Its raw mode skips normal shader processing and is not, by itself, a demonstrated way to package Slang output for BGFX.

Therefore the Slang-to-BGFX adapter is an explicit remaining integration task. It must be proven with real vertex and fragment shaders, including reflection and resource bindings, before the engine claims end-to-end custom Slang shader support. Do not route Slang-generated output directly into the current RHI shader-program API until that adapter exists and has been validated.

## Compatibility rule

Backend changes must not require project authors to rewrite their Slang source. If a backend cannot consume the engine's chosen intermediate output directly, the engine supplies or maintains the necessary adapter. Any unavoidable backend limitation should be surfaced as a capability/build diagnostic, not as an undocumented requirement to author backend-specific shader code.
