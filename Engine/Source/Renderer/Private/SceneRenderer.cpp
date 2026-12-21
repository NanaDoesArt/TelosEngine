#include "Renderer/SceneRenderer.h"

#include "Logging/Log.h"
#include "Async/ThreadContext.h"
#include "Async/ThreadPool.h"

#include "Renderer/Scene.h"
#include "Renderer/SceneDrawPacket.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <cstddef>
#include <atomic>
#include <latch>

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

        constexpr uint32_t ParallelPrimitiveThreshold = 64;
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

    FSceneDrawPacket MakeSceneDrawPacket(
        const FScenePrimitive& Primitive,
        TSharedPtr<FShaderProgram> Program)
    {
        FSceneDrawPacket Packet;
        Packet.Primitive = &Primitive;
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
        if (Primitive.BaseColorSampler.IsValid()
            && Primitive.BaseColorTexture.IsValid()
            && Primitive.BaseColorTexture->IsValid())
        {
            FSceneDrawTextureBinding Binding;
            Binding.Stage = 0;
            Binding.SamplerUniform = &Primitive.BaseColorSampler;
            Binding.Texture = Primitive.BaseColorTexture;
            Packet.TextureBindings.Add(Binding);
        }
        return Packet;
    }

    uint64_t SceneDrawPacketSortKey(const FSceneDrawPacket& Packet)
    {
        uint64_t Key = 1469598103934665603ull;
        const auto Mix = [&Key](uint64_t Value)
        {
            Key ^= Value;
            Key *= 1099511628211ull;
        };
        const auto MixPointer = [&Key, &Mix](const void* Value)
        {
            Mix(reinterpret_cast<uint64_t>(Value));
        };
        MixPointer(reinterpret_cast<const void*>(
            Packet.Program.IsValid() ? Packet.Program.Get() : nullptr));
        Mix(static_cast<uint64_t>(Packet.PipelineState.CullMode));
        Mix(static_cast<uint64_t>(Packet.PipelineState.DepthCompare));
        Mix(static_cast<uint64_t>(Packet.PipelineState.bDepthTest));
        Mix(static_cast<uint64_t>(Packet.PipelineState.bDepthWrite));
        Mix(static_cast<uint64_t>(Packet.PipelineState.bBlendEnabled));
        Mix(static_cast<uint64_t>(Packet.PipelineState.FrontFace));
        Mix(static_cast<uint64_t>(Packet.PipelineState.PolygonMode));
        Mix(static_cast<uint64_t>(Packet.PipelineState.bStencilTest));
        Mix(static_cast<uint64_t>(Packet.PipelineState.SampleCount));
        MixPointer(reinterpret_cast<const void*>(Packet.VertexBuffer.Get()));
        MixPointer(reinterpret_cast<const void*>(Packet.IndexBuffer.Get()));
        for (const FSceneDrawTextureBinding& Binding : Packet.TextureBindings)
        {
            MixPointer(reinterpret_cast<const void*>(Binding.SamplerUniform));
            MixPointer(reinterpret_cast<const void*>(Binding.Texture.Get()));
        }
        return Key;
    }

    bool SceneDrawPacketLess(const FSceneDrawPacket& A, const FSceneDrawPacket& B)
    {
        return SceneDrawPacketSortKey(A) < SceneDrawPacketSortKey(B);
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

void FSceneRenderer::EmitDraw(
    FSceneRenderContext& Context,
    const FSceneView& View,
    const FSceneDrawPacket& Packet)
{
    if (!Packet.Primitive || !Packet.Program.IsValid() || !Packet.Program->IsValid()
        || !Packet.VertexBuffer.IsValid())
    {
        return;
    }

    Context.Pass.SetPipelineState(Packet.PipelineState);
    Context.Pass.BindVertexBuffer(*Packet.VertexBuffer);
    Context.Pass.BindProgram(*Packet.Program);

    if (FShaderUniform* TimeUniform = Packet.Program->FindUniformBinding("u_time"))
        Context.Pass.SetUniform(*TimeUniform, &ElapsedTimeSeconds, 1);

    if (Packet.Primitive->ViewProjectionUniform.IsValid())
    {
        const bool bSet = Context.Pass.SetUniform(
            Packet.Primitive->ViewProjectionUniform,
            &View.ViewProjectionMatrix,
            1);
        if (!bSet)
        {
            TELOS_LOG(LogCore, Warning,
                "[Renderer] Failed to set view-projection uniform '{}' for primitive {}.",
                Packet.Primitive->ViewProjectionUniform.GetDesc().Name.CStr(),
                Packet.Primitive->Id);
        }
    }

    if (Packet.Primitive->WorldTransformUniform.IsValid())
    {
        const FMatrix4x4f WorldMatrix = Packet.Primitive->WorldTransform.ToMatrix();
        Context.Pass.SetUniform(
            Packet.Primitive->WorldTransformUniform,
            &WorldMatrix,
            1);
    }

    for (const FSceneDrawTextureBinding& Binding : Packet.TextureBindings)
    {
        if (Binding.SamplerUniform && Binding.Texture.IsValid() && Binding.Texture->IsValid())
        {
            Context.Pass.BindTexture(
                Binding.Stage,
                *Binding.SamplerUniform,
                *Binding.Texture);
        }
    }

    if (Packet.bIndexed && Packet.IndexBuffer.IsValid())
    {
        Context.Pass.BindIndexBuffer(*Packet.IndexBuffer);
        Context.Pass.DrawIndexed(Packet.IndexCount, Packet.FirstIndex);
    }
    else
    {
        Context.Pass.Draw(Packet.VertexCount, Packet.FirstVertex);
    }
}

void FSceneRenderer::RenderViewFamily(
    FSceneRenderContext& Context,
    const FSceneViewFamily& ViewFamily)
{
    FThreadContext::CheckRenderThread("FSceneRenderer::RenderViewFamily");

    if (!ViewFamily.IsValid() || ViewFamily.RenderTarget != &Context.Target || !ViewFamily.Scene)
        return;

    // u_time is an optional scene-global shader uniform. Programs that declare
    // it receive the same accumulated scene time without requiring per-component
    // animation state or a material-specific setter.
    if (std::isfinite(Context.DeltaSeconds) && Context.DeltaSeconds > 0.0f)
    {
        ElapsedTimeSeconds += Context.DeltaSeconds;
        if (ElapsedTimeSeconds > 4096.0f)
            ElapsedTimeSeconds = std::fmod(ElapsedTimeSeconds, 4096.0f);
    }

    TArray<const FScenePrimitive*> VisiblePrimitives;
    for (const FSceneView& View : ViewFamily.Views)
    {
        if (!View.IsValid())
            continue;

        VisiblePrimitives.Empty();
        GatherVisiblePrimitivesParallel(*ViewFamily.Scene, View, VisiblePrimitives);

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

        // Build programs before opening the pass. The first-use compiler may invoke
        // external tools and must not hold an active backend pass while doing so.
        for (const FScenePrimitive* Primitive : VisiblePrimitives)
        {
            if (!Primitive)
                continue;

            FindOrCreateProgram(Context, *Primitive);
        }

        Context.Pass.SetClearColor(View.BackgroundColor);
        Context.Pass.Begin(Context.Target, View.ViewRect);
        Context.Pass.Clear();

        // Build renderer-owned draw packets in scene order, then sort the
        // opaque ones by pipeline, shader and resource state. Transparent
        // draws preserve their required (scene) ordering.
        std::vector<FSceneDrawPacket> DrawPackets;
        for (const FScenePrimitive* Primitive : VisiblePrimitives)
        {
            if (!Primitive || !Primitive->IsRenderable())
                continue;

            TSharedPtr<FShaderProgram> Program = FindOrCreateProgram(Context, *Primitive);
            if (!Program.IsValid() || !Program->IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[Renderer] Primitive {} has no valid shader program; draw skipped.",
                    Primitive->Id);
                continue;
            }

            DrawPackets.push_back(MakeSceneDrawPacket(*Primitive, std::move(Program)));
        }

        std::vector<const FSceneDrawPacket*> OpaquePackets;
        std::vector<const FSceneDrawPacket*> TransparentPackets;
        for (const FSceneDrawPacket& Packet : DrawPackets)
        {
            if (Packet.IsOpaque())
                OpaquePackets.push_back(&Packet);
            else
                TransparentPackets.push_back(&Packet);
        }
        std::stable_sort(OpaquePackets.begin(), OpaquePackets.end(),
            [](const FSceneDrawPacket* A, const FSceneDrawPacket* B)
            {
                return SceneDrawPacketLess(*A, *B);
            });

        for (const FSceneDrawPacket* Packet : OpaquePackets)
            EmitDraw(Context, View, *Packet);
        for (const FSceneDrawPacket* Packet : TransparentPackets)
            EmitDraw(Context, View, *Packet);

        Context.Pass.End();
    }
}
