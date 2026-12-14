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

The shader pipeline is responsible for turning Slang source into a backend-ready shader package. Slang owns source-language compilation; the selected RHI adapter owns the final backend format and its binding metadata.

The RHI receives backend-ready shader data and creates a shader program. It must not expose Slang compiler objects, BGFX shader handles, or BGFX's source dialect in its public API.

The intended flow is:

```text
Project / Engine .slang source
          |
          v
Engine shader build pipeline
          |
          +--> Slang entry-point compilation to GLSL
          |
          +--> BGFX shaderc raw-GLSL compilation and packaging
          |
          v
Backend-ready shader package
          |
          v
RHI shader program
```

The engine owns the compiler integration and backend adapters. Slang remains the stable authoring contract even if a backend requires an intermediate representation or a backend-specific packaging step.

## Engine-owned compilation

The `Engine::Shaders` module exposes `FShaderCompiler::CompileToBGFXBinary`. A compile description identifies the Slang source, entry point, stage, compiler executables, BGFX target platform/profile, optional BGFX varying-definition file, include directories, definitions, and output path.

The implementation performs two steps:

1. `slangc` compiles the selected Slang entry point to GLSL.
2. BGFX `shaderc --raw` consumes that GLSL and emits the BGFX shader binary for the requested platform/profile.

The raw mode is specifically for GLSL input; it bypasses BGFX's normal `.sc` preprocessing. The compiler removes Slang's emitted `#version` directive before packaging, and passes an optional generated BGFX varying-definition file when supplied. This keeps BGFX's shader dialect out of authored source while still using BGFX's supported binary packaging path. The Shaders module invokes both tools through the Core child-process API without a shell.

Each entry point is compiled separately. `FShaderCompiler::CompileProgramToBGFXBinaries` compiles a vertex/fragment pair, and `LoadProgramBinary` loads and validates the stage signatures. `FShaderProgramBuilder::CompileAndCreate` then passes those bytes to `FShaderProgram`, creating the RenderCore resource on the caller's RHI device. The caller owns the resulting `FShaderProgram`. When a shader's vertex interface requires BGFX varying mappings, the paired compile descriptions must supply the same generated varying-definition path. Tool discovery and distribution are owned by the Shaders module and the engine build-tool environment; this flow adds no project-facing CMake configuration.

## Current implementation status

The C++ orchestration path and platform child-process support are in place in `Engine::Shaders`. The BGFX adapter uses Slang-generated GLSL as input to shaderc's raw mode. The end-to-end path has **not yet been smoke-tested** against the pinned Slang and BGFX tool distributions. In particular, verify that shaderc's raw path preserves the expected vertex-input and resource reflection for the engine's shader conventions before treating this as a supported runtime pipeline.

The compiler and program-creation bridge are implemented, but a project-facing shader asset/metadata pipeline and reflected binding metadata remain future work. The bridge currently requires explicit vertex and fragment compile descriptions, including their BGFX target settings and output paths.

`shaderc` is a packaging/compiler stage, not a runtime dependency of the RHI. The RHI continues to consume backend-ready bytes and does not know about Slang or compiler processes.

## Compatibility rule

Backend changes must not require project authors to rewrite their Slang source. If a backend cannot consume the engine's chosen intermediate output directly, the engine supplies or maintains the necessary adapter. Any unavoidable backend limitation should be surfaced as a capability/build diagnostic, not as an undocumented requirement to author backend-specific shader code.
