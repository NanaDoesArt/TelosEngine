# RHI Architecture and BGFX Migration

## Purpose

This document records the rendering responsibilities currently supplied by BGFX, reviews the existing TelosEngine RHI contract, and defines the engine-owned primitives required before replacing the backend.

The target is an engine-owned rendering architecture with isolated API implementations:

- **NRI** is the implementation for the modern explicit APIs selected for the engine.
- **LLGL** supplies the legacy OpenGL / OpenGL ES compatibility path, including the intended OpenGL 2.x floor where the required driver extensions are present.
- The common RHI never exposes NRI or LLGL types. The implementations do not call into or depend on one another.
- Renderer, RenderCore, Surface, Shaders, and Engine consume only TelosEngine interfaces.

This is a target contract, not a claim that the interfaces described below have already been implemented.

## Module and backend boundaries

Keep `Engine::RHI` as the common API module with no NRI or LLGL link dependency. Put the concrete implementations in separate modules (for example, `Engine::RHI_NRI` and `Engine::RHI_LLGL`). Each implementation module depends on `Engine::RHI`, owns its third-party dependency privately, and registers its own `IRHIBackend` modular feature during the standard module startup lifecycle. Engine boot depends on the backend modules privately so their providers are registered before device selection; RenderCore and Renderer never depend on either backend module.

Backend selection must not use the first provider returned by the modular-feature registry. The RHI factory must match the requested graphics API and adapter/device requirements against each provider's declared support, then apply a deterministic preference policy when the request is `Default`. For the intended initial mapping, NRI owns the selected modern explicit APIs and LLGL owns the legacy OpenGL / OpenGL ES path. If a backend cannot create the requested API/device, the failure or permitted fallback is explicit.

## Implementation status: API foundation landed

The first additive API foundation is now present in the branch:

- `RHI/Primitives.h` declares general GPU buffers, texture views, samplers, shader modules with explicit binary formats (SPIR-V, DXBC, DXIL, GLSL/ES, MSL, Metal libraries and WGSL), resource layouts, binding sets, immutable graphics/compute pipeline resources, framebuffers, native surfaces, swap chains, command allocators/lists/queues, fences, resource barriers, attachment load/store operations, and direct/indirect draw, dispatch and copy commands.
- Graphics pipeline state now describes front-face and polygon mode, depth bias/clamp, stencil operations/masks, alpha-to-coverage, sample count and per-color-attachment blend/write masks. Pipeline input supports multiple vertex streams and shader-location attributes while retaining the old single-stream layout during migration.
- Device capabilities now cover graphics/compute/copy queues, shader and resource features, resource/attachment/vertex limits, frames in flight and sample-count support. Device format capabilities can be queried separately. Buffer and texture descriptions support composable usage flags; textures include dimension, array layers and sample count.
- The native window surface and swap chain have distinct lifetimes. Swap-chain acquire/resize/present results distinguish timeout, out-of-date, surface loss and device loss.
- Resource descriptors document which pointers are borrowed, while command allocator reset, command-list submission, queue fence points and command-resource lifetime have explicit contracts.
- Legacy RHI resources derive from a common `IRHIResource` base so transitional resources can participate in generic lifetime and barrier descriptions.
- `IRHIDevice` exposes additive factories for the explicit primitives. They return empty resources / null queues by default while the BGFX backend remains in place; this is an intentional migration seam, not an assertion that the BGFX backend implements command lists yet.
- `IRHIBackend` declares API support and a selection priority. `CreateRHIDevice` tries providers in deterministic priority/name order for the requested API; explicit API requests never silently fall back to a different API.
- The BGFX adapter implements the new support query and reports the capabilities it can currently guarantee. It rejects texture dimensions/arrays/sample counts it cannot create through its existing 2D texture path.

The old `IRHIPass`, `IRHIComputePass`, BGFX program/uniform resources, and backend-owned shader compile hook remain temporarily. They will be migrated to the command-list, resource-layout, shader-module, and pipeline APIs before BGFX is deleted.

The current branch's shader-debug workflow now also listens to `Shaders-Render-RHI`. It builds the actual `Game` target and performs the existing Linux Vulkan/BGFX triangle capture while that transitional backend is still present. The first triggered run was cancelled during the dependency-install step when a subsequent commit superseded it; it did not reach CMake configuration or the `Game` build.

## Responsibilities BGFX currently hides

Replacing BGFX means replacing more than `createShader`, `submit`, and resource handles.

### Device and platform bootstrap

- The device selects a supported graphics API and initializes its native device.
- BGFX delays native initialization until the first render target is created. The engine currently calls `IRHIDevice::Initialize` before windows are created; the first window target then supplies the native window/display pair used by BGFX initialization.
- The first window target becomes the main swap chain. Additional window targets require BGFX swap-chain capability.
- Platform-specific native-window-kind handling and API support enumeration are performed inside the BGFX adapter.
- Debug mode, VSync, renderer selection, and basic capability discovery are configured at initialization.

**Replacement requirement:** device creation and surface/swap-chain creation must be distinct operations. A device must not need a window just to exist, and a window must not secretly initialize the entire device. API/adapter selection must be explicit and capability-checked.

### Frame submission and ordering

- `BeginFrame` currently only flips a Boolean.
- `EndFrame` calls `bgfx::frame()`, which advances BGFX's frame submission and internal processing.
- Each graphics or compute pass receives a BGFX view ID. IDs determine the backend's view ordering; the IDs are allocated and recycled by the device.
- A pass sets its target framebuffer and viewport before submitting work.
- `Clear` touches the view. `End` also touches an otherwise empty view, so clear-only passes still execute.
- BGFX owns its internal command recording, sorting, and backend submission behavior. TelosEngine currently does not own an explicit command queue or command-list submission contract.
- The current `WaitIdle` implementation only calls `bgfx::frame()`; it does not express a documented, verifiable GPU-idle fence contract.

**Replacement requirement:** define command recording, queue submission, frame synchronization, and presentation explicitly. Pass order must come from an engine render schedule / command submission order, not from allocating opaque view IDs. An empty pass with clear/load/store operations must still be executed. `WaitIdle` must mean actual completion, not merely advancing a frame.

### Render targets and presentation

- Offscreen targets currently create one color texture and one depth texture, combine them into a framebuffer, and expose borrowed texture views owned by that target.
- Window targets are swap chains. The main swap chain is tied to initial BGFX initialization; secondary windows use BGFX's multi-swap-chain path.
- Main-window resize calls BGFX reset; secondary-window resize updates its swap chain.
- Offscreen resize destroys and recreates attachments and refreshes the borrowed views.
- The pass API currently binds one target and one viewport; it does not describe attachment load/store operations, multiple color outputs, resolve attachments, or independent depth/stencil behavior.

**Replacement requirement:** separate a window surface/swap chain from an offscreen framebuffer. Model image acquisition and presentation, resize/suspend/recreate behavior, attachment ownership/views, color/depth/stencil attachments, load/store/clear operations, and optional resolves. Framebuffer compatibility must be part of graphics-pipeline validation.

### Resources and lifetime

- BGFX creates and destroys texture, vertex-buffer, index-buffer, uniform, shader, program, framebuffer, and compute-buffer handles.
- The current texture interface is effectively 2D: updates specify one mip and a 2D rectangle. The description has no array-layer count, sample count, texture dimension, view format, or subresource range.
- Vertex and index buffers are static-only and require initial data. There is no general GPU buffer with declared transfer, uniform, storage, indirect, or copy usage.
- Storage buffers are currently implemented using BGFX dynamic vertex buffers with a synthetic four-byte float vertex layout. This is a backend workaround, not the intended engine resource model.
- Readback uses BGFX asynchronous read followed by a busy loop that advances frames until the data is ready.
- Resource destruction is delegated to BGFX's handle lifetime behavior. Explicit backends need their own safe retirement strategy so resources are not destroyed while queued GPU work still references them.

**Replacement requirement:** expose general buffers, textures, views, samplers, and explicit usage/access declarations. Keep mapping, upload, readback, and destruction semantics backend-independent. Use fences/staging resources or an equivalent safe mechanism for asynchronous operations; do not reproduce the BGFX storage-buffer trick or busy-wait readback.

### Graphics and compute state

- Graphics state is currently mutable on a pass: culling, depth test/write/compare, and a single alpha-blend switch.
- Vertex layout is attached to the vertex-buffer description. A pass can bind only one vertex buffer and one index buffer.
- Draw submission applies a fixed BGFX write-RGB/write-alpha state, optional depth/cull/blend flags, then submits the current program.
- There is no explicit primitive topology, front-face convention, blend equation/factors, per-target blend/write mask, stencil state, rasterizer depth bias, multisampling state, scissor state, or immutable graphics pipeline object.
- Compute passes bind one compute program and resources by numeric binding, then dispatch group counts. BGFX receives explicit read/write/read-write access for storage buffers and storage images.

**Replacement requirement:** graphics and compute pipelines are immutable state objects created from shader modules, resource layouts, vertex input, attachment formats, and complete pipeline state. Command lists bind pipelines and resource sets. Resource access declarations must generate/validate API barriers where required.

### Shader and binding behavior

- Slang currently compiles each entry point to an intermediate source file and reflection JSON at runtime.
- `FShaderProgramBuilder` asks the device for compiler options and calls `IRHIDevice::CompileShader`. This places target selection and compiler ownership in the RHI.
- The BGFX adapter rewrites Slang-generated GLSL/HLSL with regular expressions, generates `varying.def.sc`, invokes `shaderc`, and reads a BGFX-specific binary container.
- RenderCore creates a separate BGFX uniform for each reflected scalar/vector/matrix or texture. Scalar/vector values are expanded into vec4 slots; matrices are transposed before BGFX upload.
- Samplers are represented as a special uniform type. Uniform buffers and storage resources are not represented by a common descriptor-set / binding-set contract.

**Replacement requirement:** Slang compilation, reflection, target translation, and shader caching belong to Engine::Shaders. RHI accepts backend-ready shader modules and creates layouts/pipelines; it does not compile source or own a shader toolchain. Resource layouts and binding sets must represent typed uniform buffers, storage buffers, sampled textures, storage textures, and samplers. Backend-specific packing, binding remapping, and matrix conventions must be derived from explicit layout metadata, not shader-source regex rewriting or hard-coded vec4 assumptions.

## Review of the current public RHI

The current interfaces are a useful prototype, but they are not yet a sufficient common contract for NRI and LLGL.

| Existing interface / type | Keep or change | Review |
|---|---|---|
| `IRHIBackend` | Expand | It exposes only a name and factory. It needs API/adapter enumeration or a supported-API query, deterministic selection, and creation from an explicit adapter/device description. "First registered backend wins" is not valid once NRI and LLGL are both registered. |
| `IRHIDevice` | Reshape | It currently owns resource creation, shader compilation, pass creation, and a global frame lifecycle. Keep it as the device/factory/capability boundary; move compilation out, and expose queues, command allocators/lists, swap chains, and synchronization. |
| `FRHIDeviceCapabilities` | Expand | The current known/compute/max-compute-bindings fields are insufficient. Capabilities and limits need granular support for shader stages/features, resource types, formats, attachment counts, samples, limits, queues, synchronization, and optional ray-tracing support. |
| `IRHITexture` / `FRHITextureDesc` | Expand | Add texture dimension, array layers, samples, full usage flags, subresource updates/copies, and separate texture views. A target attachment view must not be confused with the texture allocation that owns it. |
| `IRHIVertexBuffer`, `IRHIIndexBuffer`, `IRHIStorageBuffer` | Consolidate | Use a general buffer resource with usage flags and typed binding operations. Vertex/index/storage are usage and binding roles, not unrelated allocation systems. Preserve convenient RenderCore wrappers above it. |
| `IRHIUniform` / `FRHIUniformDesc` | Replace | A backend-created named uniform handle and the fixed Sampler/Vec4/Mat3/Mat4 types mirror BGFX. Replace with resource-layout and binding-set abstractions; scalar/vector data belongs in typed buffers or reflected binding updates. |
| `IRHIShaderProgram`, `IRHIComputeShaderProgram` | Replace | Separate shader modules from immutable graphics/compute pipelines. A linked shader program is not a complete graphics pipeline. |
| `IRHIPass`, `IRHIComputePass` | Replace | The current begin/bind/draw interface is immediate and stateful. Use command lists with explicit render-pass scopes, pipeline/resource binding, draw/dispatch, barriers, copies, and debug markers. |
| `FRHIPipelineState` | Expand/rehome | The current five fields are incomplete and mutable per pass. Move complete immutable graphics state into a pipeline description; represent viewport/scissor and other supported dynamic states on the command list. |
| `IRHIRenderTarget` | Split | A single target type currently represents both a window swap chain and an offscreen framebuffer. Separate swap-chain/surface lifecycle from framebuffer/attachment descriptions. |
| `ERHIShaderSourceLanguage`, `FRHIShaderCompileDesc`, `FRHIShaderCompilerOptions` | Remove from RHI | They expose a compiler pipeline at the RHI boundary. Keep source-language and Slang details in Shaders. RHI shader creation accepts final backend bytecode plus entry-point and stage metadata. |

## Target RHI primitive groups

The public API should be designed around the following groups. Names are descriptive targets; exact class names can be settled while implementing the interfaces.

### Device and capabilities

- Backend / adapter enumeration and deterministic device selection.
- Device description, adapter identity, supported API, feature levels, limits, format support, and queue capabilities.
- Device-owned graphics, compute, and copy queues where the active API exposes them. A backend may alias queues when the API/device does not provide separate queues.
- Debug object names and optional validation/debug layers.

Feature support should distinguish **unsupported**, **emulated**, and **native**. A feature bit alone cannot communicate whether a fallback exists or whether it is hardware accelerated.

### Commands, queues, and synchronization

- Per-frame command allocators or equivalent reusable recording storage.
- Command lists that can be recorded independently and submitted in deterministic order; this is the RHI foundation for multi-threaded renderer recording.
- Graphics render-pass scopes, compute commands, resource barriers, buffer/texture copies, viewport/scissor state, draw/indexed draw, dispatch, and debug markers.
- Queue submission with fences/timeline completion. Cross-queue waits and ownership transfers are explicit where supported.
- A frame context that manages per-frame allocators and transient upload allocations without requiring the renderer to know the backend's frames-in-flight count.
- A real wait-idle operation with a documented completion guarantee.

The RHI records and executes commands. The engine's Renderer / future RenderGraph owns draw-packet creation, material/state sorting, pass dependencies, scheduling, and parallel work distribution. Neither NRI nor LLGL owns the engine's render graph.

### Resources and bindings

- General GPU buffer descriptions with size, usage flags, CPU visibility/update policy, and debug name.
- Texture descriptions with dimension, extent, format, mip count, array layers, sample count, usage flags, and debug name.
- Texture views and buffer views for subresources / typed formats.
- Sampler descriptions and sampler resources.
- Explicit resource-layout objects derived from Slang reflection, plus binding sets that bind buffers, sampled/storage textures, and samplers.
- Upload and readback paths with asynchronous completion; blocking readback may remain as an explicitly diagnostic convenience.

Do not require descriptor sets or uniform buffers to exist on every device. The logical binding model is engine-owned and may be lowered to individual uniforms/texture units on legacy OpenGL.

### Rendering pipelines and attachments

- Shader modules created from backend-ready code and an explicit entry point/stage.
- Pipeline layouts/resource layouts.
- Immutable graphics pipeline descriptions: shader stages, vertex input streams/attributes, topology, rasterizer/cull/front-face state, depth/stencil state, blend state/write masks, multisampling, and compatible render-target formats.
- Immutable compute pipeline descriptions.
- Framebuffer descriptions with one or more color attachments, optional depth/stencil attachment, and optional resolve attachments.
- Attachment load/store operations and per-attachment clear values.
- Explicit viewport and scissor commands; multiple vertex streams and indexed/instanced draw variants as capabilities permit.

### Surfaces and presentation

- A surface is created from a native window handle without hiding device construction.
- A swap chain owns/acquires presentable images, exposes the current image view, handles resize/recreation/suspension, and presents through the appropriate queue.
- Offscreen framebuffers are independent of window swap chains.
- Multiple windows are supported by multiple swap chains where the platform/API permits it; capability failure is explicit rather than inferred from BGFX-specific behavior.

## NRI / LLGL interface fit

The common command model is supported by the actual upstream APIs, not just by a theoretical lowest common denominator:

- NRI exposes command allocators and command buffers, begin/end recording, graphics/compute/copy commands, descriptor pools and pipeline layouts, resource barriers, queue submission, fences, queue/device idle waits, and dynamic rendering attachment descriptions.
- LLGL exposes recordable command buffers, primary/secondary command-buffer execution, command-queue submission, fences and queue idle waits, render-pass objects, framebuffer/render-target handling, and swap-chain presentation.
- NRI's command buffer is documented as one-time-submit; LLGL's command buffer has explicit Begin/End recording and queue submission. TelosEngine should therefore own command-list lifetime/reuse policy and let each adapter translate it to its native allocator/recording model.
- NRI uses dynamic-rendering descriptions; LLGL may materialize an LLGL RenderPass object. A TelosEngine render-pass/attachment description can map to both without exposing either library's objects.
- Resource barriers and synchronization are not uniform across all APIs. The RHI contract should express required usage transitions and dependencies, while each device reports the features it can honor and each adapter lowers them to native barriers, implicit ordering, or a documented unsupported case.

Relevant upstream interfaces inspected: NRI `Include/NRI.h` / `Include/NRIDescs.h`, and LLGL `CommandBuffer.h`, `CommandQueue.h`, `RenderPass.h`, and `SwapChain.h`.

## Legacy OpenGL compatibility profile

The LLGL OpenGL path must not force modern-only concepts onto old devices.

For the intended OpenGL 2.x compatibility profile:

- LLGL's CMake default is `LLGL_GL_PROFILES=OpenGL Core`. The dependency integration must explicitly set `LLGL_GL_PROFILES=OpenGL Compatibility` (or `OpenGL Core + Compatibility` to build both separate renderer modules); the compatibility build enables `LLGL_GL_ENABLE_OPENGL2X`. Merely enabling LLGL's OpenGL renderer is not enough.
- LLGL's OpenGL ES renderer configuration currently exposes GLES 3.0, 3.1, and 3.2 selections. Do not claim GLES 2 support from that option.

- Support the traditional vertex/fragment shader and fixed-function raster/depth/blend capabilities available on the selected driver.
- Use Slang -> SPIR-V -> SPIRV-Cross to generate a compatible GLSL profile (GLSL 1.10/1.20 as required by the actual context and translator support). Reflection remains the engine-side source of binding metadata.
- Lower logical resource bindings to ordinary uniforms and texture units. GLSL 1.x does not provide modern descriptor sets, binding qualifiers, UBOs, or SSBOs.
- Report compute, storage buffers, storage images, and hardware ray tracing as unsupported unless the actual context exposes the necessary extension/version.
- Do not make the common renderer assume compute, descriptor sets, uniform buffers, sampler objects, instancing, or multiple render targets are universally available.
- CPU command recording may be parallel, but GL driver calls must respect the context's thread ownership and serialized execution rules.

This compatibility path is intended to keep conventional rendering viable on older GPUs, not to emulate modern compute/RT features at equal cost or pretend those features exist.

## Shader pipeline target

The target flow is:

```text
.slang source + includes + definitions
                |
                v
       Engine::Shaders
   Slang compilation + reflection
                |
                v
        target selection
       from active RHI API
                |
        +-------+---------+
        |                 |
        v                 v
  Native output       SPIR-V output
  (DXIL/MSL/WGSL)          |
                          v
                    SPIRV-Cross
                          |
                          v
                legacy GLSL profile
                for LLGL / OpenGL
        +-------+---------+
                |
                v
   shader cache keyed by source/dependency
   hashes + compiler + target + defines
                |
                v
    RHI shader modules / layouts / pipelines
```

Slang and its reflection data remain authoritative. The Shaders module owns the compiler process, target translation, dependency tracking, cache keys, cache serialization, and invalidation. The active RHI contributes target requirements and capabilities, not a compiler function. No shader compilation is added to the CMake build graph, and BGFX shader containers are not part of the runtime asset format.

## Migration order and invariants

1. Finalize the public RHI contract and migrate the current RenderCore usage to it while keeping the old backend available only as a temporary build adapter where useful.
2. Add isolated NRI and LLGL backend modules and deterministic backend/API selection. Start with one minimal graphics path on NRI and the legacy OpenGL path on LLGL.
3. Add resource layouts, pipelines, command recording/submission, swap chains, barriers, and real fence semantics to the backend implementations.
4. Move Slang target selection, SPIR-V cross-compilation for legacy GLSL, reflection-driven layout generation, and shader caching into Engine::Shaders.
5. Migrate Surface and Renderer to explicit swap-chain/frame contexts and engine-owned pass scheduling.
6. Once the new paths cover the existing rendering behavior and are validated, remove BGFX sources, dependency declarations, shaderc binaries, source-rewrite code, and stale BGFX documentation.
7. Build and inspect the actual `Game` target on CI. `Project_Game` is an internal generated target and is not the validation target.

Invariants:

- No backend types appear in RHI public headers or in RenderCore / Renderer / Surface APIs.
- NRI and LLGL never call one another.
- Renderer and RenderGraph own sorting and scheduling; the RHI does not become a second high-level renderer.
- Shaders owns Slang compilation/reflection/cache. RHI never launches shader compilers.
- Capability fallbacks are explicit and queryable; no feature is silently emulated with a performance cliff.
- Resource lifetime and synchronization are correct under multiple frames in flight and parallel command recording.
