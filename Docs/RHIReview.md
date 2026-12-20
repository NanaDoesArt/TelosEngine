# RHI Review

This review records the RHI contract and backend work found during the RHI pass. The public interface is in `Engine/Source/RHI/Public/RHI`; the current native implementation is NRI. LLGL is linked as a dependency but did not have an RHI adapter.

## Capability assessment: modern RHI baseline

The current RHI is a useful explicit-rendering prototype, not yet a complete modern rendering foundation. NRI is the only registered provider and is the intended implementation for Vulkan and Direct3D. LLGL's role is a later compatibility backend for OpenGL; it should not constrain or replace NRI's modern capabilities.

| Area | Public RHI contract | NRI implementation | Assessment |
|---|---|---|---|
| Device selection | API and adapter ordinal; capabilities and per-format query | Enumerates NRI adapters and creates the selected API | Adapter name/vendor, device ID, driver version, memory totals, and UID are now exposed. Stable UID based selection and feature-level policy remain open. |
| Resources | General buffers, texture dimensions/layers/mips/samples, views, samplers, usage flags | Creates buffers, textures, views, samplers; upload and readback buffers; synchronous tightly packed texture upload | Texture upload now requires transfer-destination usage and HOST_TRANSFER allocation. Resource retirement currently drains on device idle. |
| Pipelines and bindings | Shader modules, resource layouts/sets, graphics and compute pipelines | Implemented through NRI descriptors and native pipelines | Solid core, but reflection-to-layout construction is not integrated. Pipeline validation and capability checks need broader audit. |
| Commands | Render passes, draw/dispatch, indirect work, barriers, buffer/texture copies, resolve | Implemented; command lists are explicitly recorded and submitted | Buffer↔texture transfer and standalone resolve are now exposed. No render-pass resolve attachments, query/timestamp, push constants, or multi-draw-count-buffer API. Mip generation was removed from the common contract because it had no valid backend implementation. |
| Queues and sync | Typed queues, ordered submissions, wait/signal fence points, wait idle | Gets graphics/compute/copy queues and submits with NRI fences | Capabilities report observed queue-role aliasing. Timeline and binary fences are distinct; timeline signal values are monotonic and binary semaphores are submit-only. Device-wide locking limits independent queue throughput. |
| Presentation | Surface, swap chain, acquire, present, resize | NRI swap-chain path exists with acquire/release synchronization | Recreate/out-of-date behavior and semaphore reuse deserve conformance validation; current public fence abstraction is timeline-oriented while native present synchronization is binary. |
| Capabilities | Broad feature bits, limits, queue roles, per-format support/sample masks | Reports selected limits, format support, queue aliases, pitch alignments, and adapter details | Device-level sample count remains conservative; per-format support is authoritative. Resolve operations are still validated at command time. Feature bits must mean usable through this exact RHI path. |
| Threading | No global thread ownership contract in public interface | NRI command recording is per-list; selected device/queue calls use a device mutex | Document one-owner-per-list/allocator recording and avoid implying concurrent recording of the same object. Global serialization is safe-oriented but not a scalable multi-queue design. |

### Foundation decisions before LLGL

1. Keep NRI as the reference implementation for explicit modern APIs. Add no lowest-common-denominator restriction just to simplify LLGL.
2. Make unsupported operations visible at device/format capability queries and reject invalid combinations at resource/pipeline creation. Do not return success for an operation that is silently ignored.
3. The first transfer layer now exists: host texture upload plus buffer↔texture commands with explicit pitch and alignment, and host-readable buffers. Next, add a reusable staging allocator and asynchronous readback ticket so asset upload/readback does not rely on host-visible allocations or per-call transient setup.
4. Standalone texture resolve is now exposed. Add resolve attachments to render-pass/framebuffer descriptions and validate sample counts at texture, framebuffer, and pipeline creation boundaries.
5. Establish queue identity/alias reporting, binary versus timeline synchronization semantics, fence value rules, and per-queue retirement before relying on asynchronous multi-queue work.
6. Add adapter/device identity and diagnostic properties, then validate every limit at creation. Keep optional modern facilities (bindless descriptors, queries/timestamps, push constants, ray tracing) as explicit later additions instead of claiming them now.
7. LLGL may report a smaller supported subset. It must reject unsupported operations cleanly and must not force the NRI contract to erase modern functionality.

## Fixed in this pass

- NRI submission now rejects command lists and fences created by a different device, and rejects command lists that have not completed `End()` successfully.
- NRI submissions, queue-idle waits, device-idle waits, and deferred destruction now share a device synchronization lock. This removes unsynchronized access to the deferred destruction vectors and prevents a device-idle wait from racing a new submit.
- NRI command-list creation now rejects allocators from another device.
- NRI texture-view barriers now transition only the view’s mip/layer range. Explicit subresource transitions use a documented flattened `layer * NumMips + mip` index and are range checked.
- Finite NRI fence waits now honor their timeout by polling the NRI fence value. NRI has no timed host-wait entry point.
- Buffer and texture-view descriptors now reject out-of-range spans at validation time. Texture descriptions reject invalid dimension combinations, including cube maps that are not square or do not have a multiple of six layers, and multisampled mip chains.
- NRI texture-view and swap-chain creation now reject resources associated with another device.
- LLGL renderer selection now follows the target platform: desktop OpenGL, mobile OpenGL ES 3, or WebGL under Emscripten. Previously all renderer implementations were disabled; enabling OpenGL ES unconditionally also triggered LLGL's missing EGL/GLESv3 failure on desktop.
- LLGL desktop builds use the Core OpenGL profile. The pinned Compatibility profile omits GLX MESA/EXT swap-interval declarations that its Linux context references, causing compile errors for `glXSwapIntervalMESA` and `glXSwapIntervalEXT`.

## Remaining RHI contract defects

### Resource ownership and device identity

- RHI resource descriptors mostly borrow raw pointers. NRI now checks backend/device identity on its main command, view, framebuffer, copy, barrier, and presentation paths, but this must be kept as a conformance requirement for every new entry point and backend. These checks cannot prevent callers from destroying a borrowed resource while another thread uses it.
- Every backend wrapper stores a raw device pointer. Destroying a device before its resources leaves wrappers able to call into a destroyed native device. The engine needs an explicit device-before-resource shutdown contract or shared internal device state that keeps native lifetime alive until wrappers retire.
- Command-list documentation requires referenced resources to survive GPU use, while NRI defers destruction only until the next device-wide idle. This is safe but can force broad stalls and does not provide per-queue retirement. A submission-retirement model should replace device-wide draining before the RHI is used for sustained multi-queue workloads.
- Command allocator reset has no internal check that all command lists recorded from it have completed. The public comment currently leaves that entirely to callers; backend validation/debug tracking should catch premature reset.

### Queues and synchronization

- NRI queue aliasing is now reported by comparing native queue identities. The public capability model does not yet describe per-queue operation masks or present-queue identity.
- NRI device-level serialization currently prioritizes correctness and can serialize submissions to independent queues. Replace this with per-native-queue locks plus a coordinated device-idle barrier once the NRI external-synchronization requirements are verified for the pinned version.
- The NRI command-list recording state is not synchronized. Each command list and allocator must be single-thread-owned while recording/resetting; that rule should be explicit, with optional debug owner-thread checks.
- Timeline fence monotonicity is not validated: callers can signal decreasing/repeated values or wait on a value that can never be signaled. Define and enforce value rules for every backend.
- `IRHISwapChain::AcquireNextImage` returns a fence point but NRI uses binary swap-chain semaphores with special values. Its public fence model must distinguish binary acquire/present synchronization from monotonic timeline fences, or the adapter must provide an explicit translation with verified reuse rules.
- A queue submission with no command lists is currently accepted. Specify whether fence-only submissions are legal and validate that contract consistently.

### Operations and resource descriptions

- `FNRITexture::Update` now uses NRI's synchronous host-transfer path for the supported uncompressed formats. It is intentionally not the scalable async staging path; add a reusable staging allocator and upload tickets before high-volume streaming.
- Mip generation was removed from the command-list contract because the declaration was a permanent failure stub. A compute-based mip utility can be added as a higher-level renderer service.
- Buffer↔texture transfer and standalone resolve now have explicit commands. Add render-pass resolve attachments and asynchronous readback completion before describing the MSAA and readback paths as complete.
- NRI’s finite fence wait is now correct but polls. A backend-neutral timeout contract should allow efficient native timed waits without changing the result semantics.
- Buffer updates/readbacks, texture updates, indirect arguments, vertex layouts, copy regions, and render areas need consistent overflow-safe bounds validation before any native call.
- Texture subresource state is not tracked. Barriers accept a caller-provided old state without checking it, and no backend can diagnose missing or mismatched transitions. Add optional debug state tracking after the API’s state ownership model is settled.
- `FRHIRenderPassDesc::IsValid`, framebuffer validation, binding-set validation, and vertex-layout validation are too shallow. Validate attachment counts/formats/sample counts/dimensions and resource binding completeness at creation/begin boundaries.
- NRI format support and `SupportedSampleCounts` are reported globally or conservatively; several capabilities are not per format. Ensure resource creation rejects unsupported formats/sample counts and capability queries match actual native support.
- Pipeline and resource layout descriptions borrow arrays and strings. Confirm every backend copies metadata it needs and never keeps caller-owned temporary storage.

## LLGL backend requirements

The pinned LLGL API exposes exactly one `CommandQueue` from a render system. Its adapter must return the same queue wrapper for graphics, compute, and copy, while reporting that all three queue roles are available only if the selected renderer supports the operations. It must not claim independent hardware queues. Queue submission must serialize calls to LLGL’s singleton queue. LLGL OpenGL contexts also keep queue/presentation work on the render thread, so `SupportsDedicatedQueueSubmissionThread()` must remain false.

LLGL has command buffers with `Begin`/`End`, render-pass encoders, graphics and compute encoders, resource creation, a single command queue, and queue fences. A complete adapter still needs:

- renderer selection and failure diagnostics for OpenGL/OpenGL ES 3;
- LLGL resource wrappers and strict adapter/device identity checks;
- shader format and entry-point translation for GLSL/GLSL ES (and rejection of unsupported SPIR-V/DXIL/MSL inputs);
- resource layouts/binding sets, vertex input, graphics and compute pipelines, and render-pass/framebuffer mapping;
- buffer upload/readback and texture upload behavior with validated pitches/ranges;
- copy and indirect dispatch/draw capability handling;
- swap-chain surface creation, image acquire/present sequencing, resize, and context-thread rules;
- timeline and binary public fence semantics on top of LLGL’s queue fence model;
- capability reporting based on the selected LLGL renderer, not assumptions shared across OpenGL and OpenGL ES.

Do not register LLGL as a usable backend until its required entry points are implemented. Linking its renderer libraries alone does not provide RHI functionality.

## Suggested implementation order

1. Finish NRI ownership validation and resource/command bounds checks; add debug assertions for allocator and command-list thread/state rules.
2. Finish the common fence model, including binary swap-chain acquire/present synchronization and timeline fence monotonicity; queue-role aliasing is now reported.
3. Implement LLGL device, resources, command recording, queue, fence, and swap-chain wrappers behind the existing private backend interface.
4. Add render-pass resolve attachments, then implement an engine-level compute mip-generation utility and asynchronous staging/readback service.
5. Add focused backend conformance coverage for ownership rejection, queue ordering, fence timeout/value behavior, resize/acquire/present, and descriptor range validation.
