#include "Renderer/SceneRenderer.h"

#include "Logging/Log.h"
#include "Async/ThreadContext.h"
#include "Async/ThreadPool.h"

#include "Renderer/Scene.h"
#include "RenderCore/DrawList.h"

#include "Containers/Map.h"

#include <cstdint>
#include <chrono>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <latch>
#include <limits>
#include <utility>

namespace
{
    bool AreStringArraysEqual(const TArray<FString>& A, const TArray<FString>& B)
    {
        if (A.Num() != B.Num())
            return false;

        for (int32_t Index = 0; Index < A.Num(); ++Index)
        {
            if (A[Index] != B[Index])
                return false;
        }
        return true;
    }

    bool AreShaderSourcesEqual(
        const FShaderProgramSourceDesc& A,
        const FShaderProgramSourceDesc& B)
    {
        return A.VertexSourcePath == B.VertexSourcePath
            && A.FragmentSourcePath == B.FragmentSourcePath
            && A.VertexSource == B.VertexSource
            && A.FragmentSource == B.FragmentSource
            && A.VertexEntryPoint == B.VertexEntryPoint
            && A.FragmentEntryPoint == B.FragmentEntryPoint
            && A.WorkingDirectory == B.WorkingDirectory
            && A.DebugName == B.DebugName
            && A.bKeepIntermediate == B.bKeepIntermediate
            && AreStringArraysEqual(A.IncludeDirectories, B.IncludeDirectories)
            && AreStringArraysEqual(A.Definitions, B.Definitions);
    }

    // Scene data is immutable for the duration of RenderViewFamily: all Game-to-Render
    // mutations are serialized through FRenderThread. Workers therefore read the same
    // scene concurrently but write to independent result arrays. RHI recording remains
    // exclusively on the Render Thread after this barrier.
    void GatherVisiblePrimitivesParallel(
        const FScene& Scene,
        const FSceneView& View,
        TArray<const FScenePrimitive*>& OutPrimitives)
    {
        auto GatherSerial = [&]()
        {
            Scene.GatherVisiblePrimitives(View.VisibilityMask, OutPrimitives);
            for (int32_t Index = OutPrimitives.Num() - 1; Index >= 0; --Index)
            {
                const FScenePrimitive* Primitive = OutPrimitives[Index];
                if (!Primitive || (Primitive->bHasBounds
                    && !View.IntersectsSphere(Primitive->BoundsCenter, Primitive->BoundsRadius)))
                {
                    OutPrimitives.RemoveAt(Index);
                }
            }
        };

        // Avoid worker and latch overhead for small scenes.
        constexpr uint32_t ParallelPrimitiveThreshold = 256;
        const uint32_t PrimitiveCount = Scene.GetPrimitiveCount();
        const uint32_t WorkerCount = FThreadPool::Get().GetThreadCount();

        if (PrimitiveCount < ParallelPrimitiveThreshold || WorkerCount < 2)
        {
            GatherSerial();
            return;
        }

        const uint32_t ChunksBySize =
            (PrimitiveCount + ParallelPrimitiveThreshold - 1) / ParallelPrimitiveThreshold;
        const uint32_t TaskCount = std::min(WorkerCount, ChunksBySize);
        const uint32_t ChunkSize = (PrimitiveCount + TaskCount - 1) / TaskCount;

        TArray<TArray<const FScenePrimitive*>> TaskResults;
        for (uint32_t TaskIndex = 0; TaskIndex < TaskCount; ++TaskIndex)
            TaskResults.Emplace();

        std::latch Completion(static_cast<std::ptrdiff_t>(TaskCount));
        std::atomic<bool> bTaskFailed{false};

        for (uint32_t TaskIndex = 0; TaskIndex < TaskCount; ++TaskIndex)
        {
            const uint32_t FirstPrimitive = TaskIndex * ChunkSize;
            const uint32_t EndPrimitive = std::min(PrimitiveCount, FirstPrimitive + ChunkSize);
            TArray<const FScenePrimitive*>* LocalResults = &TaskResults[static_cast<int32_t>(TaskIndex)];
            const FScene* ScenePtr = &Scene;
            const FSceneView* ViewPtr = &View;

            auto GatherChunk = [ScenePtr, ViewPtr, LocalResults, FirstPrimitive, EndPrimitive,
                                &Completion, &bTaskFailed]()
            {
                try
                {
                    for (uint32_t PrimitiveIndex = FirstPrimitive; PrimitiveIndex < EndPrimitive; ++PrimitiveIndex)
                    {
                        const FScenePrimitive* Primitive = ScenePtr->GetPrimitiveAt(PrimitiveIndex);
                        if (!Primitive || !Primitive->IsRenderable()
                            || (Primitive->VisibilityMask & ViewPtr->VisibilityMask) == 0
                            || (Primitive->bHasBounds
                                && !ViewPtr->IntersectsSphere(Primitive->BoundsCenter, Primitive->BoundsRadius)))
                        {
                            continue;
                        }

                        LocalResults->Add(Primitive);
                    }
                }
                catch (...)
                {
                    // Never allow a worker exception to bypass the latch countdown.
                    // The Render Thread will discard partial results and retry serially.
                    bTaskFailed.store(true, std::memory_order_relaxed);
                }

                Completion.count_down();
            };

            // When the pool is unavailable or shutting down, execute this chunk on
            // the Render Thread so the result remains complete and deterministic.
            bool bSubmitted = false;
            try
            {
                bSubmitted = FThreadPool::Get().SubmitLambda(GatherChunk);
            }
            catch (...)
            {
                bTaskFailed.store(true, std::memory_order_relaxed);
            }

            if (!bSubmitted)
                GatherChunk();
        }

        Completion.wait();

        if (bTaskFailed.load(std::memory_order_relaxed))
        {
            GatherSerial();
            return;
        }

        OutPrimitives.Empty();
        for (const TArray<const FScenePrimitive*>& LocalResults : TaskResults)
            for (const FScenePrimitive* Primitive : LocalResults)
                OutPrimitives.Add(Primitive);
    }

    bool IsScenePipelineStateReorderable(const FRenderPipelineState& State)
    {
        const bool bDepthComparisonResolvesVisibility =
            State.DepthCompare == ERenderDepthCompare::Less
            || State.DepthCompare == ERenderDepthCompare::LessEqual
            || State.DepthCompare == ERenderDepthCompare::Greater
            || State.DepthCompare == ERenderDepthCompare::GreaterEqual;

        // Only conventional depth-resolved opaque draws are reorderable.
        // Always/Never/Equal/NotEqual comparisons, stencil effects, alpha-to-coverage,
        // blending, and explicit per-attachment blend state can all be order-dependent.
        return State.bDepthTest
            && State.bDepthWrite
            && bDepthComparisonResolvesVisibility
            && !State.bStencilTest
            && !State.bAlphaToCoverage
            && !State.bBlendEnabled
            && State.ColorBlendStates.Num() == 0;
    }

    bool AreUniformBindingsEqual(const FShaderUniform& A, const FShaderUniform& B)
    {
        if (A.IsValid() != B.IsValid())
            return false;
        return !A.IsValid()
            || (A.GetDesc().Name == B.GetDesc().Name
                && A.GetDesc().Count == B.GetDesc().Count);
    }

    bool AreInstanceTexturesEqual(
        const TArray<FDrawTextureBinding>& A,
        const TArray<FDrawTextureBinding>& B)
    {
        if (A.Num() != B.Num())
            return false;

        for (int32_t Index = 0; Index < A.Num(); ++Index)
        {
            const FDrawTextureBinding& Left = A[Index];
            const FDrawTextureBinding& Right = B[Index];
            if (Left.Stage != Right.Stage
                || !AreUniformBindingsEqual(Left.SamplerUniform, Right.SamplerUniform)
                || Left.Texture.Get() != Right.Texture.Get())
            {
                return false;
            }

            if (Left.Texture.IsValid()
                && Left.Texture->GetGeneration() != Right.Texture->GetGeneration())
            {
                return false;
            }
        }
        return true;
    }

    uint64_t MakeResolvedSceneSortKey(
        uint64_t PrimitiveSortKey,
        const FShaderProgram* Program,
        uint64_t ProgramGeneration)
    {
        uint64_t Hash = 1469598103934665603ull;
        const auto Mix = [&Hash](uint64_t Value)
        {
            Hash ^= Value;
            Hash *= 1099511628211ull;
        };
        Mix(PrimitiveSortKey);
        Mix(reinterpret_cast<std::uintptr_t>(Program));
        Mix(ProgramGeneration);
        return Hash;
    }

    bool CanInstanceScenePrimitives(
        const FScenePrimitive& A,
        const FScenePrimitive& B,
        const FShaderProgram* ProgramA,
        const FShaderProgram* ProgramB)
    {
        // Instancing is limited to consecutive, state-identical primitives.
        // The strict opaque/depth-resolved policy avoids changing transparent
        // ordering or any other order-dependent scene behavior.
        if (!ProgramA || ProgramA != ProgramB
            || !IsScenePipelineStateReorderable(A.PipelineState)
            || !IsScenePipelineStateReorderable(B.PipelineState)
            || !(A.PipelineState == B.PipelineState)
            || A.VertexBuffer.Get() != B.VertexBuffer.Get()
            || A.IndexBuffer.Get() != B.IndexBuffer.Get()
            || A.IndexCount != B.IndexCount
            || A.FirstIndex != B.FirstIndex
            || A.VertexCount != B.VertexCount
            || A.FirstVertex != B.FirstVertex
            || !AreUniformBindingsEqual(A.ViewProjectionUniform, B.ViewProjectionUniform)
            || !AreInstanceTexturesEqual(A.TextureBindings, B.TextureBindings))
        {
            return false;
        }

        if (A.VertexBuffer.IsValid()
            && A.VertexBuffer->GetGeneration() != B.VertexBuffer->GetGeneration())
        {
            return false;
        }
        if (A.IndexBuffer.IsValid()
            && A.IndexBuffer->GetGeneration() != B.IndexBuffer->GetGeneration())
        {
            return false;
        }
        return true;
    }

    void BuildSceneDrawPacket(
        const FScenePrimitive& Primitive,
        const FSceneView& View,
        float ElapsedTime,
        TSharedPtr<FShaderProgram> Program,
        const FShaderUniform* TimeUniform,
        const FShaderUniform* InstanceTransformsUniform,
        const FMatrix4x4f* InstanceTransforms,
        uint16_t InstanceCount,
        const FShaderUniform* ViewProjectionUniform,
        FDrawPacket& Packet)
    {
        Packet.Program = std::move(Program);
        Packet.PipelineState = Primitive.PipelineState;
        Packet.VertexBuffer = Primitive.VertexBuffer;
        if (Primitive.IndexCount > 0)
        {
            Packet.bIndexed = true;
            Packet.IndexBuffer = Primitive.IndexBuffer;
            Packet.IndexCount = Primitive.IndexCount;
            Packet.FirstIndex = Primitive.FirstIndex;
        }
        Packet.VertexCount = Primitive.VertexCount;
        Packet.FirstVertex = Primitive.FirstVertex;
        Packet.InstanceCount = InstanceCount;
        Packet.BorrowTextureBindings(Primitive.TextureBindings);

        if (TimeUniform)
            Packet.SetUniform(*TimeUniform, ElapsedTime, 1);

        if (Primitive.ViewProjectionUniform.IsValid())
        {
            // Scene primitives may carry a name-only placeholder uniform. Prefer
            // the program-owned handle so parameter resolution is cached; fall
            // back to the primitive handle for generic scene data.
            if (!ViewProjectionUniform && Packet.Program.IsValid())
            {
                ViewProjectionUniform = Packet.Program->FindUniformBinding(
                    Primitive.ViewProjectionUniform.GetDesc().Name.CStr());
            }
            const FShaderUniform& Uniform =
                (ViewProjectionUniform && ViewProjectionUniform->IsValid())
                ? *ViewProjectionUniform : Primitive.ViewProjectionUniform;
            Packet.SetUniform(Uniform, View.ViewProjectionMatrix, 1);
        }

        if (InstanceTransformsUniform && InstanceTransforms && InstanceCount > 0)
        {
            const uint64_t ByteSize64 =
                static_cast<uint64_t>(sizeof(FMatrix4x4f)) * InstanceCount;
            if (ByteSize64 <= std::numeric_limits<uint32_t>::max())
            {
                Packet.SetUniformData(
                    *InstanceTransformsUniform,
                    InstanceTransforms,
                    static_cast<uint32_t>(ByteSize64),
                    InstanceCount);
            }
        }
        else if (Primitive.WorldTransformUniform.IsValid())
        {
            Packet.SetUniform(Primitive.WorldTransformUniform, Primitive.CachedWorldMatrix, 1);
        }
    }
}

FSceneRenderer::~FSceneRenderer() = default;

TSharedPtr<FShaderProgram> FSceneRenderer::FindOrCreateProgram(
    FSceneRenderContext& Context,
    const FScenePrimitive& Primitive)
{
    if (Primitive.Program.IsValid() && Primitive.Program->IsValid())
        return Primitive.Program;

    if (!Context.ShaderPrograms)
        return TSharedPtr<FShaderProgram>();

    FRenderDevice* Device = Context.Target.GetRenderDevice();
    if (!Device)
        return TSharedPtr<FShaderProgram>();

    ++ProgramCacheClock;
    if (ProgramCacheClock == 0)
        ++ProgramCacheClock;

    for (FCachedProgram& Cached : CachedPrograms)
    {
        if (!AreShaderSourcesEqual(Cached.SourceDesc, Primitive.ShaderSource))
            continue;

        Cached.LastUsed = ProgramCacheClock;
        // Retain failed compiles too, so an unchanged broken source does not
        // repeatedly launch the external compiler every frame.
        return Cached.Program.IsValid() && Cached.Program->IsValid()
            ? Cached.Program
            : TSharedPtr<FShaderProgram>();
    }

    // Bound cache growth for tools and long-running sessions that generate or
    // hot-reload many distinct shader sources. Shared programs already retained
    // by in-flight render work remain alive after their cache entry is evicted.
    if (CachedPrograms.Num() >= static_cast<int32_t>(MaxCachedPrograms))
    {
        int32_t LeastRecentlyUsed = 0;
        for (int32_t Index = 1; Index < CachedPrograms.Num(); ++Index)
        {
            if (CachedPrograms[Index].LastUsed < CachedPrograms[LeastRecentlyUsed].LastUsed)
                LeastRecentlyUsed = Index;
        }
        CachedPrograms.RemoveAt(LeastRecentlyUsed);
    }

    FCachedProgram& Cached = CachedPrograms.Emplace();
    Cached.SourceDesc = Primitive.ShaderSource;
    Cached.LastUsed = ProgramCacheClock;
    Cached.Program = MakeShared<FShaderProgram>();

    if (!Context.ShaderPrograms->CreateProgram(
        *Device, Primitive.ShaderSource, *Cached.Program))
    {
        TELOS_LOG(LogCore, Warning,
            "[Renderer] Failed to create shader program '{}'.",
            Primitive.ShaderSource.DebugName.CStr());
        return TSharedPtr<FShaderProgram>();
    }

    return Cached.Program;
}

void FSceneRenderer::RenderViewFamily(
    FSceneRenderContext& Context,
    const FSceneViewFamily& ViewFamily)
{
    FThreadContext::CheckRenderThread("FSceneRenderer::RenderViewFamily");

    if (!ViewFamily.IsValid() || ViewFamily.RenderTarget != &Context.Target || !ViewFamily.Scene)
        return;

    using FClock = std::chrono::steady_clock;
    const bool bCollectStats = Context.bEnableStats;
    const auto ElapsedMs = [](FClock::time_point Start, FClock::time_point End) -> double
    {
        return std::chrono::duration<double, std::milli>(End - Start).count();
    };
    FClock::time_point StageStart = bCollectStats ? FClock::now() : FClock::time_point{};

    // u_time is an optional scene-global shader uniform. Programs that declare
    // it receive the same accumulated wall time without requiring per-component
    // animation state or a material-specific setter. Accumulating the actual
    // elapsed time makes the result independent of frame pacing and platform.
    const double RealDeltaSeconds = std::chrono::duration<double>(
        FClock::now() - LastElapsedTime).count();
    LastElapsedTime = FClock::now();
    if (std::isfinite(RealDeltaSeconds) && RealDeltaSeconds > 0.0)
    {
        ElapsedTimeSeconds += static_cast<float>(RealDeltaSeconds);
        if (ElapsedTimeSeconds > 4096.0f)
            ElapsedTimeSeconds = std::fmod(ElapsedTimeSeconds, 4096.0f);
    }

    VisiblePrimitives.Empty();
    ResolvedPrograms.Empty();
    for (const FSceneView& View : ViewFamily.Views)
    {
        if (!View.IsValid())
            continue;

        VisiblePrimitives.Empty();
        SceneProgramBindings.Empty();
        StageStart = bCollectStats ? FClock::now() : FClock::time_point{};
        GatherVisiblePrimitivesParallel(*ViewFamily.Scene, View, VisiblePrimitives);
        const double VisibilityMs = bCollectStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        if (!bLoggedInitialSceneState)
        {
            TELOS_LOG(LogCore, Info,
                "[Renderer] First scene view: primitives={}, visible={}, rect=({}, {}, {}x{}), target={}x{}.",
                ViewFamily.Scene->GetPrimitiveCount(),
                VisiblePrimitives.Num(),
                View.ViewRect.Min.X, View.ViewRect.Min.Y, View.ViewRect.Width(), View.ViewRect.Height(),
                Context.Target.GetWidth(), Context.Target.GetHeight());
            bLoggedInitialSceneState = true;
        }

        // Resolve shader programs before opening the pass, then sort only visible
        // indices. The packed scene array and its parallel-gather pointers stay intact.
        StageStart = bCollectStats ? FClock::now() : FClock::time_point{};
        ResolvedPrograms.SetNum(VisiblePrimitives.Num());
        for (int32_t PrimitiveIndex = 0; PrimitiveIndex < VisiblePrimitives.Num(); ++PrimitiveIndex)
        {
            const FScenePrimitive* Primitive = VisiblePrimitives[PrimitiveIndex];
            ResolvedPrograms[PrimitiveIndex] = Primitive
                ? FindOrCreateProgram(Context, *Primitive)
                : TSharedPtr<FShaderProgram>();
        }
        const double ProgramResolveMs = bCollectStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        // Sort keys are refreshed on scene mutations. Resolve each program's
        // resource generation once per unique program, not inside sort comparisons.
        StageStart = bCollectStats ? FClock::now() : FClock::time_point{};
        ScenePrimitiveOrder.Empty();
        OrderedPrimitiveIndices.Empty();
        SceneSortEntries.Empty();
        SceneSortEntries.Reserve(VisiblePrimitives.Num());
        ProgramSortGenerations.Empty();
        for (int32_t PrimitiveIndex = 0; PrimitiveIndex < VisiblePrimitives.Num(); ++PrimitiveIndex)
        {
            const FScenePrimitive* Primitive = VisiblePrimitives[PrimitiveIndex];
            const TSharedPtr<FShaderProgram>& Program = ResolvedPrograms[PrimitiveIndex];
            if (Primitive && Program.IsValid() && Program->IsValid()
                && IsScenePipelineStateReorderable(Primitive->PipelineState))
            {
                const FShaderProgram* ProgramPtr = Program.Get();
                uint64_t* Generation = ProgramSortGenerations.Find(ProgramPtr);
                if (!Generation)
                {
                    ProgramSortGenerations.Add(ProgramPtr, Program->GetResourceGeneration());
                    Generation = ProgramSortGenerations.Find(ProgramPtr);
                }
                FSceneSortEntry& Entry = SceneSortEntries.Emplace();
                Entry.Key = MakeResolvedSceneSortKey(
                    Primitive->SortKey, ProgramPtr, *Generation);
                Entry.Index = PrimitiveIndex;
            }
            else
            {
                OrderedPrimitiveIndices.Add(PrimitiveIndex);
            }
        }

        // Sort compact key/index pairs so comparisons touch contiguous memory
        // instead of randomly indexing the per-primitive key array.
        std::sort(SceneSortEntries.begin(), SceneSortEntries.end(),
            [](const FSceneSortEntry& A, const FSceneSortEntry& B)
            {
                return A.Key != B.Key ? A.Key < B.Key : A.Index < B.Index;
            });
        ScenePrimitiveOrder.Reserve(VisiblePrimitives.Num());
        for (const FSceneSortEntry& Entry : SceneSortEntries)
            ScenePrimitiveOrder.Add(Entry.Index);
        const int32_t ReorderablePrimitiveCount = ScenePrimitiveOrder.Num();
        for (int32_t PrimitiveIndex : OrderedPrimitiveIndices)
            ScenePrimitiveOrder.Add(PrimitiveIndex);
        const double PrimitiveSortMs = bCollectStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        StageStart = bCollectStats ? FClock::now() : FClock::time_point{};
        Context.Pass.SetClearColor(View.BackgroundColor);
        if (!Context.Pass.Begin(Context.Target, View.ViewRect))
        {
            TELOS_LOG(LogCore, Warning, "[Renderer] Failed to begin the scene render pass.");
            continue;
        }
        Context.Pass.Clear();
        const double PassSetupMs = bCollectStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        // Build packets in the sorted opaque prefix followed by the untouched
        // submission order for non-reorderable primitives.
        StageStart = bCollectStats ? FClock::now() : FClock::time_point{};
        DrawList.Clear();
        DrawList.Reserve(VisiblePrimitives.Num());
        const auto ResolveSceneProgramBindings =
            [this](FShaderProgram* Program) -> FSceneProgramBindings*
            {
                if (!Program)
                    return nullptr;
                for (FSceneProgramBindings& Entry : SceneProgramBindings)
                    if (Entry.Program == Program)
                        return &Entry;
                FSceneProgramBindings& Entry = SceneProgramBindings.Emplace();
                Entry.Program = Program;
                Entry.TimeUniform = Program->FindUniformBinding("u_time");
                Entry.InstanceTransformsUniform = Program->FindUniformBinding("u_worldTransforms");
                Entry.ViewProjectionUniform = Program->FindUniformBinding("u_viewProjection");
                return &Entry;
            };
        uint64_t InstanceCountForView = 0;
        for (int32_t OrderIndex = 0; OrderIndex < ScenePrimitiveOrder.Num();)
        {
            const int32_t VisibleIndex = ScenePrimitiveOrder[OrderIndex];
            const FScenePrimitive* Primitive = VisiblePrimitives[VisibleIndex];
            if (!Primitive)
            {
                ++OrderIndex;
                continue;
            }
            TSharedPtr<FShaderProgram> Program = ResolvedPrograms[VisibleIndex];
            if (!Program.IsValid() || !Program->IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[Renderer] Primitive {} has no valid shader program; draw skipped.", Primitive->Id);
                ++OrderIndex;
                continue;
            }

            FSceneProgramBindings* ProgramBindings = ResolveSceneProgramBindings(Program.Get());
            FShaderUniform* InstanceUniform = ProgramBindings
                ? ProgramBindings->InstanceTransformsUniform : nullptr;
            const uint16_t InstanceUniformCount = InstanceUniform
                ? InstanceUniform->GetDesc().Count : 1;
            uint16_t InstanceCount = 1;
            if (OrderIndex < ReorderablePrimitiveCount && InstanceUniform && InstanceUniformCount > 1)
            {
                while (InstanceCount < InstanceUniformCount
                    && OrderIndex + InstanceCount < ReorderablePrimitiveCount)
                {
                    const int32_t CandidateVisibleIndex = ScenePrimitiveOrder[OrderIndex + InstanceCount];
                    const FScenePrimitive* Candidate = VisiblePrimitives[CandidateVisibleIndex];
                    const TSharedPtr<FShaderProgram>& CandidateProgram = ResolvedPrograms[CandidateVisibleIndex];
                    if (!Candidate
                        || !CanInstanceScenePrimitives(*Primitive, *Candidate, Program.Get(), CandidateProgram.Get()))
                        break;
                    ++InstanceCount;
                }
            }

            const FMatrix4x4f* InstanceTransforms = nullptr;
            if (InstanceUniform)
            {
                InstanceTransformScratch.SetNum(InstanceCount);
                for (uint16_t InstanceIndex = 0; InstanceIndex < InstanceCount; ++InstanceIndex)
                {
                    const int32_t InstanceVisibleIndex = ScenePrimitiveOrder[OrderIndex + InstanceIndex];
                    InstanceTransformScratch[InstanceIndex] =
                        VisiblePrimitives[InstanceVisibleIndex]->CachedWorldMatrix;
                }
                InstanceTransforms = InstanceTransformScratch.GetData();
            }

            InstanceCountForView += InstanceCount;
            if (InstanceCount > 1 && !bLoggedInstancing)
            {
                TELOS_LOG(LogCore, Info,
                    "[Renderer] Batched {} compatible opaque instances into one draw.", InstanceCount);
                bLoggedInstancing = true;
            }
            BuildSceneDrawPacket(*Primitive, View, ElapsedTimeSeconds, std::move(Program),
                ProgramBindings ? ProgramBindings->TimeUniform : nullptr,
                InstanceUniform, InstanceTransforms, InstanceCount,
                ProgramBindings ? ProgramBindings->ViewProjectionUniform : nullptr,
                DrawList.AddPacket());
            OrderIndex += InstanceCount;
        }

        const double PacketBuildMs = bCollectStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        StageStart = bCollectStats ? FClock::now() : FClock::time_point{};
        EmitState.Reset();
        // ScenePrimitiveOrder already sorts the opaque prefix and appends
        // order-dependent primitives in their original order. Preserve that
        // ordering here instead of sorting the completed packets a second time.
        DrawList.Emit(Context.Pass, EmitState);
        const double DrawEmitMs = bCollectStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        StageStart = bCollectStats ? FClock::now() : FClock::time_point{};
        Context.Pass.End();
        const double PassEndMs = bCollectStats
            ? ElapsedMs(StageStart, FClock::now()) : 0.0;

        if (bCollectStats)
        {
            ++RenderStatsViewCount;
            RenderStatsPrimitiveCount += ViewFamily.Scene->GetPrimitiveCount();
            RenderStatsVisiblePrimitiveCount += static_cast<uint64_t>(VisiblePrimitives.Num());
            RenderStatsDrawPacketCount += static_cast<uint64_t>(DrawList.Num());
            RenderStatsInstanceCount += InstanceCountForView;
            RenderStatsVisibilityMs += VisibilityMs;
            RenderStatsProgramResolveMs += ProgramResolveMs;
            RenderStatsPrimitiveSortMs += PrimitiveSortMs;
            RenderStatsPassSetupMs += PassSetupMs;
            RenderStatsPacketBuildMs += PacketBuildMs;
            RenderStatsDrawEmitMs += DrawEmitMs;
            RenderStatsPassEndMs += PassEndMs;

            if (RenderStatsViewCount >= 120)
            {
                const double Scale = 1.0 / static_cast<double>(RenderStatsViewCount);
                TELOS_LOG(LogCore, Info,
                    "[RendererStats] views={} primitives_avg={} visible_avg={} packets_avg={} "
                    "instances_avg={} avg_ms: visibility={} program_resolve={} primitive_sort={} "
                    "pass_setup={} packet_build={} draw_emit={} pass_end={}.",
                    RenderStatsViewCount,
                    static_cast<double>(RenderStatsPrimitiveCount) * Scale,
                    static_cast<double>(RenderStatsVisiblePrimitiveCount) * Scale,
                    static_cast<double>(RenderStatsDrawPacketCount) * Scale,
                    static_cast<double>(RenderStatsInstanceCount) * Scale,
                    RenderStatsVisibilityMs * Scale,
                    RenderStatsProgramResolveMs * Scale,
                    RenderStatsPrimitiveSortMs * Scale,
                    RenderStatsPassSetupMs * Scale,
                    RenderStatsPacketBuildMs * Scale,
                    RenderStatsDrawEmitMs * Scale,
                    RenderStatsPassEndMs * Scale);

                RenderStatsViewCount = 0;
                RenderStatsPrimitiveCount = 0;
                RenderStatsVisiblePrimitiveCount = 0;
                RenderStatsDrawPacketCount = 0;
                RenderStatsInstanceCount = 0;
                RenderStatsVisibilityMs = 0.0;
                RenderStatsProgramResolveMs = 0.0;
                RenderStatsPrimitiveSortMs = 0.0;
                RenderStatsPassSetupMs = 0.0;
                RenderStatsPacketBuildMs = 0.0;
                RenderStatsDrawEmitMs = 0.0;
                RenderStatsPassEndMs = 0.0;
            }
        }

        // Clear borrowed views after synchronous emission and before scene mutation can occur.
        DrawList.Clear();
    }
}
