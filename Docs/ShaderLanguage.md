# Shader Language

Slang is the user-facing shader authoring language of TelosEngine. Projects author `.slang` source; they do not author BGFX shader dialects or maintain a separate shader for each graphics API.

## Authoring contract

- Engine and project shaders use Slang source.
- Entry points use Slang/HLSL-style declarations and semantics.
- Engine::Shaders owns Slang compilation, reflection, target translation, dependency tracking, and shader caching.
- RenderCore and Renderer consume engine shader-program / pipeline abstractions. They do not launch compiler processes.
- RHI consumes backend-ready shader modules and creates resource layouts and pipelines. It does not compile shader source, invoke shader tools, or package vendor-specific shader containers.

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

The active RHI API and its reported capabilities determine the shader target, but compilation remains inside Engine::Shaders. The RHI describes what it can consume; it does not own a compiler entry point.

The intended flow is:

1. Compile Slang entry points and collect Slang reflection.
2. Select a target appropriate to the active API/device (for example SPIR-V, DXIL, MSL, WGSL, or a compatible GLSL profile).
3. Where the target requires it, translate the Slang output through an engine-owned translator. The legacy OpenGL path uses SPIR-V followed by SPIRV-Cross to generate a GLSL profile supported by the actual context.
4. Generate the resource-layout metadata from reflection and the selected target's binding rules.
5. Cache the compiled stages and metadata using source/include hashes, compiler/translator versions, target/profile, defines, and relevant layout options.
6. Create RHI shader modules and immutable graphics/compute pipelines from the cached output.

Legacy GLSL is a compatibility target, not a second authoring language. Reflection remains the source of truth for engine parameter names and logical bindings; the translation step maps those bindings to the older GLSL uniform and texture-unit model.

## Build-system boundary

Shader source compilation is not a CMake target or a CMake custom build step. CMake builds engine code and its declared dependencies. Engine::Shaders or the engine asset/cook pipeline invokes the checked-in shader tools at the appropriate runtime/cook stage and reuses cached outputs. No project should need to run a per-launch shader compile when a valid cached artifact already exists.

## Current migration status

The current branch still has runtime compilation debt:

- `FSlangShaderProgramFactory` creates a unique temporary directory for each program creation and invokes `slangc` for each shader stage.
- `FShaderCompiler` currently emits an intermediate source file and reflection JSON. It resolves `slangc` by walking parent directories from the executable and working directory to find `BuildTools/<host-platform>`.
- `FSceneRenderer` caches a program by primitive and source description only for the lifetime of the process. This avoids recompiling an unchanged primitive every frame, but it is not a persistent shader cache and does not reuse compiled artifacts across launches.
- The former `Templates/ShaderCompilation.cmake` helper was included by the root CMake file, but its `telos_compile_slang_shader()` function had no call sites in the inspected CMake project/module files. That helper and its include have been removed. This removes an unused CMake helper; it does not remove the active runtime compiler path.
- BGFX, its `shaderc` dependency/tools, source normalization, and binary creation are still present until the replacement shader-module/pipeline path is implemented.

These are migration tasks, not completed features. The replacement must add a persistent cache and deterministic compiler/tool resolution before claiming that shaders no longer rebuild on each launch.

## Compatibility and capabilities

Not every graphics API or GPU supports every shader feature. The RHI exposes device capabilities and limits; renderer features choose native, emulated, or unsupported paths deliberately.

The legacy OpenGL path is for conventional vertex/fragment rendering. Compute shaders, storage buffers/images, hardware ray tracing, and other modern features are unavailable unless the active OpenGL context exposes the required version or extensions. The renderer must not assume modern descriptor sets or uniform buffers exist on every device; the logical binding model is lowered to the resources supported by the selected backend.

## Migration note

The previous BGFX pipeline compiled Slang output to intermediate GLSL/HLSL, rewrote that source for BGFX, invoked `shaderc`, and constructed BGFX's private shader binary format. That implementation is being replaced. BGFX shader containers, BGFX source directives, and BGFX-specific compiler rules are not part of the TelosEngine shader contract.
