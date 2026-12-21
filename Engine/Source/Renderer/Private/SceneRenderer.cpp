#include "Renderer/SceneRenderer.h"

#include "Logging/Log.h"
#include "Async/ThreadContext.h"
#include "Async/ThreadPool.h"

#include "Renderer/Scene.h"

#include <algorithm>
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

}

FSceneRenderer::~FSceneRenderer() = default;

TSharedPtr<FShaderProgram> FSceneRenderer::FindOrCreateProgram(
    FSceneRenderContext& Context,
    const FScenePrimitive& Primitive)
{
    if (Primitive.Program.IsValid() && Primitive.Program->IsValid())
    {
        return Primitive.Program;
    }

    if (!Context.ShaderPrograms)
    {
        return TSharedPtr<FShaderProgram>();
    }

    FRenderDevice* Device = Context.Target.GetRenderDevice();
    if (!Device)
    {
        return TSharedPtr<FShaderProgram>();
    }

    for (int32_t Index = 0; Index < CachedPrograms.Num(); ++Index)
    {
        FCachedProgram& Cached = CachedPrograms[Index];
        if (Cached.PrimitiveId != Primitive.Id)
            continue;

        if (AreShaderSourcesEqual(Cached.SourceDesc, Primitive.ShaderSource))
        {
            // A failed compile is retained too, so a broken shader does not spawn
            // another compiler process every frame. Changing the source retries it.
            return Cached.Program.IsValid() && Cached.Program->IsValid()
                ? Cached.Program
                : TSharedPtr<FShaderProgram>();
        }

        // Updating a primitive's source invalidates its previous GPU program.
        CachedPrograms.RemoveAt(Index);
        break;
    }

    CachedPrograms.Emplace();
    FCachedProgram& Cached = CachedPrograms[CachedPrograms.Num() - 1];
    Cached.PrimitiveId = Primitive.Id;
    Cached.SourceDesc = Primitive.ShaderSource;
    Cached.Program = MakeShared<FShaderProgram>();

    if (!Context.ShaderPrograms->CreateProgram(
        *Device,
        Primitive.ShaderSource,
        *Cached.Program))
    {
        TELOS_LOG(LogCore, Warning,
            "[Renderer] Failed to create shader program '{}' for primitive {}.",
            Primitive.ShaderSource.DebugName.CStr(), Primitive.Id);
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

            for (const FScenePrimitive* Primitive : VisiblePrimitives)
            {
                if (!Primitive)
                    continue;

                const FRenderVertexBufferDesc* VertexDesc =
                    Primitive->VertexBuffer.IsValid() ? &Primitive->VertexBuffer->GetDesc() : nullptr;
                TELOS_LOG(LogCore, Info,
                    "[Renderer] Primitive {}: renderable={}, vertexBuffer={}, size={}, stride={}, vertices={}, indices={}, viewProjectionUniform='{}'.",
                    Primitive->Id,
                    Primitive->IsRenderable(),
                    Primitive->VertexBuffer.IsValid() && Primitive->VertexBuffer->IsValid(),
                    VertexDesc ? VertexDesc->Size : 0,
                    VertexDesc ? VertexDesc->Layout.Stride : 0,
                    Primitive->VertexCount,
                    Primitive->IndexCount,
                    Primitive->ViewProjectionUniform.IsValid()
                        ? Primitive->ViewProjectionUniform.GetDesc().Name.CStr()
                        : "<none>");
            }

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

            Context.Pass.SetPipelineState(Primitive->PipelineState);
            Context.Pass.BindVertexBuffer(Primitive->VertexBuffer);
            Context.Pass.BindProgram(Program);

            if (Primitive->ViewProjectionUniform.IsValid())
            {
                const bool bSet = Context.Pass.SetUniform(
                    Primitive->ViewProjectionUniform,
                    &View.ViewProjectionMatrix,
                    1);
                if (!bSet)
                {
                    TELOS_LOG(LogCore, Warning,
                        "[Renderer] Failed to set view-projection uniform '{}' for primitive {}.",
                        Primitive->ViewProjectionUniform.GetDesc().Name.CStr(),
                        Primitive->Id);
                }
            }

            if (Primitive->WorldTransformUniform.IsValid())
            {
                const FMatrix4x4f WorldMatrix = Primitive->WorldTransform.ToMatrix();
                Context.Pass.SetUniform(
                    Primitive->WorldTransformUniform,
                    &WorldMatrix,
                    1);
            }

            if (Primitive->BaseColorSampler.IsValid() && Primitive->BaseColorTexture.IsValid()
                && Primitive->BaseColorTexture->IsValid())
            {
                Context.Pass.BindTexture(
                    0,
                    Primitive->BaseColorSampler,
                    Primitive->BaseColorTexture);
            }

            if (Primitive->IndexCount > 0)
            {
                Context.Pass.BindIndexBuffer(Primitive->IndexBuffer);
                Context.Pass.DrawIndexed(Primitive->IndexCount, Primitive->FirstIndex);
            }
            else
            {
                Context.Pass.Draw(Primitive->VertexCount, Primitive->FirstVertex);
            }
        }

        Context.Pass.End();
    }
}
