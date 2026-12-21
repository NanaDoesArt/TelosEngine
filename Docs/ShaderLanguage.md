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

## Scene-provided animation time

The scene renderer recognizes an optional scalar float uniform named
`u_time`. When a program declares it, the renderer uploads accumulated scene
time in seconds for each draw. This lets ordinary graphics shaders animate
procedural fields, vertex motion, materials, and effects without storing a
separate clock on every primitive.

The name is a renderer convention, not a Slang builtin. Shaders that do not
declare `u_time` are unaffected. Code that records an `FRenderPass` directly
outside `FSceneRenderer` must set this uniform itself, like any other
user-defined shader parameter.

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

## Descriptor register spaces

Descriptor binding identity is a `(RegisterSpace, Binding)` pair, matching
HLSL/Slang register spaces and explicit graphics APIs' descriptor-set
semantics. Engine::Shaders owns the space assignment; shader source declares
ordinary Slang resources without backend-specific register or space qualifiers.

| Slang register class | Engine register space | RHI layout role |
| --- | --- | --- |
| Constant buffers (`cbuffer`, `ConstantBuffer`) | 0 | Graphics: dynamic root descriptor; compute: descriptor set |
| Textures (`Texture*`) | 1 | Sampled descriptor set |
| Samplers (`SamplerState`) | 2 | Sampler descriptor set |
| Storage buffers/textures (`RW*`, `StructuredBuffer`, etc.) | 3 | Storage descriptor set |

Slang compiles each register class into one SPIR-V binding namespace, so
Engine::Shaders applies a disjoint compile-time shift per class
(`ShaderBindingClassStride = 1024`). Reflection normalizes the shifted
bindings back to canonical `(RegisterSpace, Binding)` pairs. For SPIR-V
targets, Engine::Shaders also rewrites the module's `Binding` and
`DescriptorSet` decorations to those canonical pairs before the module reaches
the RHI, so no backend receives compilation-only binding values.

The RHI resource layout carries the space explicitly, and command lists bind
descriptor sets by register space rather than by array position. NRI maps that
space onto its native pipeline-layout register spaces and allocates descriptor
sets by the pipeline layout's native set index; the RHI never exposes that
internal index. Each space uses one binding model: space 0 graphics constant
buffers are root descriptors (NRI/Vulkan descriptor sets do not support
dynamic offsets), while descriptor-set ranges may not be mixed with root
descriptors in the same space. Binding indices within a space are limited to
the compile-time class stride.

## Build-system boundary

Shader source compilation is not a CMake target or a CMake custom build step.
CMake builds engine code and declared third-party dependencies. Engine::Shaders
or the asset/cook pipeline invokes the checked-in Slang compiler at the
appropriate compile/cook stage and reuses cached outputs.

## Current implementation status

- The pinned `slangc` host tool compiles shader stages and produces Slang
  reflection JSON.
- Vulkan uses Slang SPIR-V output. Direct3D and Metal select their native Slang
  targets.
- Desktop OpenGL compiles to SPIR-V first, then Engine::Shaders lowers it with
  SPIRV-Cross to GLSL 3.30 for graphics stages. Compute translation emits GLSL
  4.30 and must be rejected unless the device reports OpenGL 4.3 compute
  support. Separate Slang texture/sampler parameters are combined for GLSL and
  their generated names are retained with the RenderCore program metadata.
- Slang output and intermediate reflection are currently created under a
  temporary program directory and removed after RHI program creation.
- The compiler records Slang depfile paths, including imported sources, in
  `FShaderStageReflection::Dependencies`, then carries them into the created
  RenderCore program as `GetSourceDependencies()` metadata.
- `FSceneRenderer` caches GPU programs for the lifetime of the renderer, but
  there is no persistent compiled-stage cache that uses the dependency list for
  source invalidation.
- OpenGL ES has no ESSL lowering path yet. Metal shader target selection exists,
  but an LLGL Metal adapter is not implemented. These APIs must not be advertised
  as usable until their end-to-end paths are wired and verified.

The shader module is not feature-complete. The next required pieces are a
persistent cache keyed by source and imported dependency contents, compiler and
translator versions, target/profile, defines, and matrix/binding options;
capability-derived target selection; explicit diagnostics and failure results;
and precompile/cook support that lets projects detect shader errors before
runtime. Runtime shader compilation should remain a development fallback rather
than the only way to prepare programs.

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
