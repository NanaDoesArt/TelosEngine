# Shader Language

Slang is the user-facing shader authoring language of TelosEngine. Projects
author `.slang` source; they do not author separate source files for each
graphics API.

## Authoring contract

- Engine and project shaders use Slang source.
- Entry points use Slang/HLSL-style declarations and semantics.
- Engine::Shaders owns Slang compilation, reflection, target translation,
  dependency tracking, and shader caching.
- RenderCore and Renderer consume engine shader-program and pipeline
  abstractions; they do not launch compiler processes.
- RHI consumes backend-ready shader modules and creates resource layouts and
  pipelines. It does not compile shader source or invoke host compiler tools.

## Example source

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

## Target selection and compilation

The active RHI backend and its reported capabilities determine the shader
target, but compilation remains inside Engine::Shaders. The RHI describes
what it can consume; it does not own a compiler entry point.

The target pipeline is responsible for:

1. Compiling Slang entry points and collecting Slang reflection.
2. Selecting output appropriate to the active backend and device, such as
   SPIR-V, DXIL, MSL, WGSL, or a supported GLSL profile.
3. Translating output only where the selected backend requires it.
4. Building resource-layout metadata from reflection and target binding rules.
5. Caching compiled stages and metadata by source/include hashes,
   compiler/translator versions, target/profile, defines, and layout options.
6. Creating RHI shader modules and immutable graphics/compute pipelines from
   those cached outputs.

Reflection is the source of truth for engine parameter names and logical
bindings. Backend-specific binding rules are applied when generating the
resource layout; they are not encoded into the Slang authoring source.

## Build-system boundary

Shader source compilation is not a CMake target or a CMake custom build step.
CMake builds engine code and declared third-party dependencies. Engine::Shaders
or the asset/cook pipeline invokes the checked-in Slang compiler at the
appropriate compile/cook stage and reuses cached outputs.

## Current migration status

The current branch is midway through the renderer replacement:

- The pinned `slangc` host tool and Slang reflection path remain.
- `FSlangShaderProgramFactory` still creates temporary output directories
  and invokes `slangc` during program creation.
- `FSceneRenderer` currently caches programs only for the lifetime of the
  process; it does not yet reuse compiled artifacts across launches.
- The previous RHI backend implementation, its private shader compiler,
  executable tools, and backend-specific shader container format have been removed.
- Backend target translation, the persistent shader cache, and the complete
  shader-module/resource-layout/pipeline handoff are still migration work.

The new RHI depends on LLGL and NRI as implementation libraries. They are
ordinary third-party dependencies of the existing RHI module, not separate
engine modules. Neither library becomes a second shader-authoring language.

## Compatibility and capabilities

Not every graphics API or GPU supports every shader feature. The RHI exposes
device capabilities and limits; renderer features choose native, emulated, or
unsupported paths deliberately.

A compatibility OpenGL context may support only conventional vertex/fragment
rendering. Compute shaders, storage buffers/images, ray tracing, and other
modern features require the appropriate API version or extensions. The
renderer must lower logical resource bindings to capabilities exposed by the
selected backend rather than assuming every device supports the same model.
