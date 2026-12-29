# RHI Architecture and NRI / LLGL Migration

## Purpose

This document records the rendering responsibilities currently supplied by BGFX, reviews the existing TelosEngine RHI contract, and defines the engine-owned primitives required before replacing the backend.

The target is an engine-owned rendering architecture with isolated API implementations:

- **NRI** is the implementation for the modern explicit APIs selected for the engine.
- **LLGL** supplies the legacy OpenGL / OpenGL ES compatibility path, including the intended OpenGL 2.x floor where the required driver extensions are present.
- The common RHI never exposes NRI or LLGL types. The implementations do not call into or depend on one another.
- Renderer, RenderCore, Surface, Shaders, and Engine consume only TelosEngine interfaces.

This is a target contract, not a claim that the interfaces described below have already been implemented.

## Module and backend boundaries

`Engine::RHI` is the sole runtime module for the rendering hardware interface and its concrete API adapters. NRI and LLGL are private third-party dependencies of this module, declared through the existing `THIRD_PARTY_DEPENDENCIES` list in `Engine/Source/RHI/Build.cmake`. The backend implementations live under `Engine/Source/RHI/Private`; they do not have their own module folders, module entry points, or boot-graph edges. Engine already depends on `Engine::RHI`, while RenderCore, Renderer, and Surface consume only the engine-owned RHI contracts they need.

Backend selection must not use the first provider returned by the modular-feature registry. The RHI factory must match the requested graphics API and adapter/device requirements against each provider's declared support, then apply a deterministic preference policy when the request is `Default`. For the intended initial mapping, NRI owns the selected modern explicit APIs and LLGL owns the legacy OpenGL / OpenGL ES path. If a backend cannot create the requested API/device, the failure or permitted fallback is explicit.

## Implementation status: NRI foundation active, LLGL adapter pending

The branch contains a substantial backend-neutral API declaration layer and an active NRI provider. The declarations describe the common contract; they must not be read as a claim that either backend implements every operation listed here.

Present in the branch:

- `RHI/Primitives.h` declares the resource, shader-module, layout/binding, graphics/compute pipeline, framebuffer, surface, swap-chain, command allocator/list/queue, fence, barrier, copy, draw, and dispatch primitives needed by the target architecture.
- The device capability and format descriptions cover API support, queue classes, resource limits, attachment limits, sample counts, and feature reporting.
- `IRHIDevice` is an explicit pure-virtual contract. Backend implementations must supply the full interface; there are no default no-op resource factories.
- `IRHIBackend` provides API support queries, deterministic priority, and device construction. `CreateRHIDevice` orders providers by priority and backend name, then tries eligible providers for the requested API.
- Engine::Shaders currently invokes the pinned Slang compiler and reads its reflection output. Slang is the user-facing shader language; the RHI contract accepts compiled shader modules and does not own shader compilation.

Current status:

- The NRI provider is registered and implements device/adapter selection, buffers and textures, shader modules, resource and binding layouts, graphics and compute pipelines, command recording, barriers, copies, queues, fences, and swap-chain acquire/present for its supported APIs.
- NRI currently selects Vulkan on non-Windows and D3D12 on Windows for `Default`. Explicit D3D11, D3D12, and Vulkan requests are mapped where available. There is no LLGL provider yet; linking LLGL alone does not make OpenGL work.
- NRI exposes graphics, compute, and copy queues when the selected adapter supplies them. Queue roles can be absent, and the current capabilities do not say whether present queues are physically distinct or alias the same native queue.
- Texture upload is a synchronous tightly packed host transfer for textures created with transfer-destination usage. Command lists also expose aligned buffer↔texture transfers and a standalone color/depth resolve operation. These commands require callers to provide the appropriate resource usages and state transitions.
- Mip generation is not part of the common command-list contract because NRI had no general native mip-generation command and the earlier declaration was a permanent failure stub. Use a compute pipeline for mip generation until a concrete utility is designed.
- The public command model has draw/dispatch indirect and buffer-to-buffer and texture-to-texture copies. It still has no render-pass resolve attachments, query/timestamp API, descriptor indexing/bindless model, or push constants.
- Device info now exposes adapter name and vendor, device ID, driver version, memory totals, and UID. Capabilities expose observed queue aliasing, individual binding limits, dimension limits, and texture-transfer pitch alignments. Timeline and binary fences are separate types; timeline signals must increase monotonically, while binary fences are used only as queue wait/signal points. These are the NRI adapter's current values, not a promise that every future adapter can provide all details.
- Slang compilation and reflection exist in Shaders. End-to-end reflection-driven layout generation and target-specific shader packaging remain separate integration work.
- `IRHIBackend` remains private to RHI. `Engine::RHI` privately links NRI and LLGL dependencies, but only NRI currently provides a device.

The pinned LLGL source unconditionally enables the CSharp project language on MSVC, even when its managed wrappers are disabled. The dependency acquisition step removes that unused language declaration before configuring LLGL, so the engine still builds LLGL as a C/C++ dependency without requiring a C# compiler. The adjustment is generated in the build tree; it does not add a patch directory or backend module to the source layout. Its desktop OpenGL renderer is configured with `LLGL_GL_PROFILES=OpenGL Compatibility`.

The two legacy `shaderc` binaries are stale BGFX build artifacts: the current shader compiler invokes `slangc`, and no current shader source or workflow uses BGFX `shaderc`.

## BGFX responsibilities to preserve

Replacing BGFX means replacing more than `createShader`, `submit`, and resource handles.

### Device and platform bootstrap

- The device selects a supported graphics API and initializes its native device.
- BGFX delays native initialization until the first render target is created. The engine currently calls `IRHIDevice::Initialize` before windows are created; the first window target then supplies the native window/display pair used by BGFX initialization.
- The first window target becomes the main swap chain. Additional window targets require BGFX swap-chain capability.
- Platform-specific native-window-kind handling and API support enumeration are performed inside the BGFX adapter.
- Debug mode, VSync, renderer selection, and basic capability discovery are configured at initialization.

**Replacement requirement:** device creation and surface/swap-chain creation must be distinct operations. A device must not need a window just to exist, and a window must not secretly initialize the entire device. API/adapter selection must be explicit and capability-checked.

### Project startup settings

`Game/Config/Engine.ini` exposes the main-window settings through the reflected
`RDefaultEngine` config section. `WindowWidth` and `WindowHeight` size the native
window. `GameResolutionWidth` and `GameResolutionHeight` set the logical scene
and Surface UI resolution independently; zero for both follows the drawable
size. `VSync` controls swap-chain presentation synchronization. It is separate
from `[Engine] FrameRate`, where zero means uncapped software frame pacing.
`UpscalingFilter` selects the scene-texture presentation filter: `Nearest`,
`Bilinear`, or `FXAA`. Nearest uses point sampling; Bilinear uses linear
sampling; FXAA uses linear sampling and applies edge-aware anti-aliasing in the
fullscreen composition shader. The compositor clamps sampling to the scene
texture edge so filtering cannot wrap the last row onto the first.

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

## Desktop OpenGL profile

The current dependency configuration enables LLGL's OpenGL Core renderer. It
does not claim OpenGL 2.x compatibility or OpenGL ES support. Desktop graphics
shaders target GLSL 3.30 through Slang SPIR-V and SPIRV-Cross. Compute lowering
targets GLSL 4.30 and must be capability-gated against the created context.

- Keep shader language/profile selection tied to actual device capabilities.
- Reflection provides logical binding metadata; the LLGL adapter must lower
  those bindings to GL uniforms, texture units, and supported buffer interfaces.
- Report compute, storage buffers, and storage images as unavailable when the
  context lacks the required version or extensions.
- CPU command recording may be parallel, but GL driver calls must respect the
  context's thread ownership and serialized execution rules.
- Add a separate ESSL target and translator configuration before advertising
  OpenGL ES support. Do not route GLES through the desktop GLSL 3.30 path.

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
        +-------+-----------------+
        |       |         |       |
        v       v         v       v
    DXIL/DXBC  MSL     SPIR-V   SPIR-V
                         |        |
                         |        v
                         |   SPIRV-Cross
                         |        |
                         |        v
                         |   GLSL 3.30
                         |  desktop OpenGL
                         v
                      Vulkan RHI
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

1. Keep `IRHIBackend` private to `Engine::RHI` and select concrete providers through the RHI-owned factory.
2. Implement the NRI and LLGL adapters inside `Engine/Source/RHI/Private`, using the existing module dependency declarations. Do not introduce backend runtime modules or modify the Engine boot graph for implementation details.
3. Implement device/adapter selection and the complete `IRHIDevice` lifecycle on NRI first (Vulkan and D3D12), then LLGL (desktop OpenGL Compatibility; GLES 3.x where available).
4. Implement and validate buffers, textures/views, samplers, shader modules, reflection-derived resource layouts/binding sets, graphics/compute pipelines, framebuffers, command allocation/recording/submission, barriers, swap-chain acquire/present, and fence-backed synchronization. Keep each feature capability-gated where a backend cannot provide it.
5. Complete the Slang-to-RHI path: target selection, SPIR-V cross-compilation for the legacy GLSL profile, reflection-driven layout generation, shader-module creation, and cache integration in Engine::Shaders.
6. Migrate Surface and Renderer to explicit frame contexts and engine-owned pass scheduling, then verify parity with the BGFX-responsibility checklist above.
7. Remove the remaining BGFX references and artifacts (including the stale lock entries and `shaderc` binaries) only after source, dependency packages, and actual `Game` CI builds no longer require them.
8. Build and inspect the actual `Game` target on CI. `Project_Game` is an internal generated target and is not the validation target.

Invariants:

- No backend types appear in RHI public headers or in RenderCore / Renderer / Surface APIs.
- NRI and LLGL never call one another.
- Renderer and RenderGraph own sorting and scheduling; the RHI does not become a second high-level renderer.
- Shaders owns Slang compilation/reflection/cache. RHI never launches shader compilers.
- Capability fallbacks are explicit and queryable; no feature is silently emulated with a performance cliff.
- Resource lifetime and synchronization are correct under multiple frames in flight and parallel command recording.


## Queue submission thread ownership

Queue submission and swap-chain presentation are backend operations with thread-affinity requirements. The RHI device therefore exposes `SupportsDedicatedQueueSubmissionThread()`, which defaults to `false`. A backend must explicitly opt in only when its native API and device implementation permit queue submission and presentation to be serialized on a dedicated host thread.

RenderCore creates an internal RHI submission thread only for opted-in devices. Calls made through `FRenderDevice::ExecuteRHICommand()` are synchronous from the caller's perspective: the command is executed by the RHI owner and its success result is returned before the caller proceeds. This preserves command-list, fence and present-wait lifetimes while ensuring that all submissions for the device use one serialized owner.

The Render Thread remains responsible for scene preparation, command-list recording, pipeline and descriptor setup, and render-pass orchestration. The RHI thread is limited to backend queue submission, presentation, device-idle and shutdown operations; it does not inspect scene or gameplay objects.

Backends that do not opt in execute these operations inline on the Render Thread. In particular, context-bound APIs must keep their context ownership rules rather than being moved to an arbitrary worker thread. The current NRI backend opts in for Vulkan and Direct3D 12; all other backends retain the inline fallback until their threading guarantees are explicitly established.

The RHI submission handoff does not wait for GPU completion. Per-frame command allocators, command lists and fences are still protected by the RenderCore frame-resource rings, which wait only when an individual frame slot is reused. Resource destruction remains separately synchronized through the current conservative retirement path.
