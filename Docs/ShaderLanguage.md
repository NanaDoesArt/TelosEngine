# Shader Language

Slang is the shader authoring language of TelosEngine.

This is a user-facing engine contract, not a statement about which compiler or graphics backend happens to implement rendering. Engine shaders and project-authored custom shaders use Slang source. Project authors should not need to write BGFX shader source or maintain a separate shader for each RHI backend.

## Authoring contract

- Shader source is stored as `.slang` files.
- Shader entry points use Slang/HLSL-style declarations and semantics.
- The engine owns Slang compilation, shader reflection, and runtime packaging; the active RHI backend owns final target selection and binary generation.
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

The example illustrates the authoring language and entry-point style. The default engine scene exercises this vertex-color triangle path through the BGFX runtime.

## Compiler and RHI boundary

The shader pipeline is responsible for turning Slang source into a backend-ready shader package. Slang owns source-language compilation; the selected RHI adapter owns the final backend format and its binding metadata.

The RHI receives backend-ready shader data and creates a shader program. It must not expose Slang compiler objects, BGFX shader handles, or BGFX's source dialect in its public API.

The intended flow is:

```text
Project / Engine .slang source
          |
          v
Engine::Shaders (Slang compilation)
          |
          v
Intermediate shader source
          |
          v
Active IRHI device
          |
          +--> Backend-owned compiler / translator
          +--> Backend-specific binary and metadata
          |
          v
RHI shader program
```

The engine owns the compiler integration and backend adapters. Slang remains the stable authoring contract even if a backend requires an intermediate representation or a backend-specific packaging step.

## Engine-owned compilation

The `Engine::Shaders` module exposes Slang-to-intermediate compilation. A compile description identifies the Slang source, entry point, stage, optional Slang compiler override, include directories, definitions, and intermediate output path. It contains no BGFX target or compiler settings.

The implementation performs two steps:

1. `slangc` compiles the selected Slang entry point to the engine's intermediate GLSL source.
2. The active RHI device compiles that intermediate representation using the backend's own compiler or translator.

For BGFX, the RHI adapter invokes `shaderc --raw` and selects a shaderc profile from the active BGFX renderer. OpenGL consumes intermediate GLSL; Vulkan, Direct3D, and Metal consume intermediate HLSL. The adapter normalizes Slang's generated entry point, flattened parameter-group cbuffers, and vertex-input struct into the declarations and reflection metadata expected by BGFX, while keeping those details out of the Shaders module's public API.

Each entry point is compiled separately. `FShaderCompiler::CompileProgramToIntermediate` compiles the vertex/fragment pair without selecting a graphics backend. `FShaderProgramBuilder::CompileAndCreate` then asks the supplied RHI device to compile each intermediate stage and passes the opaque resulting bytes to `FShaderProgram`. The caller owns the resulting `FShaderProgram`. The BGFX adapter resolves the active renderer's shaderc target internally; BGFX compiler details are not part of the shader module's public API.

## Current implementation status

The C++ orchestration path and platform child-process support are split across `Engine::Shaders` and the RHI backend. Slang compilation is backend-independent; the BGFX adapter consumes the intermediate GLSL or HLSL using shaderc raw mode. The end-to-end path is smoke-tested against the pinned Slang and BGFX tool distributions through the default vertex-color triangle, including real `POSITION` and `COLOR0` vertex-buffer inputs.

The compiler and program-creation bridge are implemented, but a project-facing shader asset/metadata pipeline and reflected binding metadata remain future work. The bridge currently requires explicit vertex and fragment compile descriptions and intermediate output paths.

`shaderc` is invoked by the BGFX backend only when a shader is being compiled; it is not linked into the RHI or used by the render loop. Normal rendering continues to consume backend-ready bytes and does not know about Slang or compiler processes.

## Compatibility rule

Backend changes must not require project authors to rewrite their Slang source. If a backend cannot consume the engine's chosen intermediate output directly, the engine supplies or maintains the necessary adapter. Any unavoidable backend limitation should be surfaced as a capability/build diagnostic, not as an undocumented requirement to author backend-specific shader code.
