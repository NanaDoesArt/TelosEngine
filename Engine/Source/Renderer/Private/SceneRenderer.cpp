#include "Renderer/SceneRenderer.h"

#include "Logging/Log.h"
#include "Async/ThreadContext.h"

#include "Renderer/Scene.h"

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
}

FSceneRenderer::~FSceneRenderer() = default;

FShaderProgram* FSceneRenderer::FindOrCreateProgram(
    FSceneRenderContext& Context,
    const FScenePrimitive& Primitive)
{
    if (Primitive.Program && Primitive.Program->IsValid())
    {
        return Primitive.Program;
    }

    if (!Context.ShaderPrograms)
    {
        return nullptr;
    }

    FRenderDevice* Device = Context.Target.GetRenderDevice();
    if (!Device)
    {
        return nullptr;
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
                ? Cached.Program.Get()
                : nullptr;
        }

        // Updating a primitive's source invalidates its previous GPU program.
        CachedPrograms.RemoveAt(Index);
        break;
    }

    CachedPrograms.Emplace();
    FCachedProgram& Cached = CachedPrograms[CachedPrograms.Num() - 1];
    Cached.PrimitiveId = Primitive.Id;
    Cached.SourceDesc = Primitive.ShaderSource;
    Cached.Program = MakeUnique<FShaderProgram>();

    if (!Context.ShaderPrograms->CreateProgram(
        *Device,
        Primitive.ShaderSource,
        *Cached.Program))
    {
        return nullptr;
    }

    return Cached.Program.Get();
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
        ViewFamily.Scene->GatherVisiblePrimitives(View.VisibilityMask, VisiblePrimitives);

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

                const FRHIVertexBufferDesc* VertexDesc =
                    Primitive->VertexBuffer ? &Primitive->VertexBuffer->GetDesc() : nullptr;
                TELOS_LOG(LogCore, Info,
                    "[Renderer] Primitive {}: renderable={}, vertexBuffer={}, size={}, stride={}, vertices={}, indices={}, viewProjectionUniform='{}'.",
                    Primitive->Id,
                    Primitive->IsRenderable(),
                    Primitive->VertexBuffer && Primitive->VertexBuffer->IsValid(),
                    VertexDesc ? VertexDesc->Size : 0,
                    VertexDesc ? VertexDesc->Layout.Stride : 0,
                    Primitive->VertexCount,
                    Primitive->IndexCount,
                    Primitive->ViewProjectionUniform
                        ? Primitive->ViewProjectionUniform->GetDesc().Name.CStr()
                        : "<none>");
            }

            bLoggedInitialSceneState = true;
        }

        // Build programs before opening the pass. The first-use compiler may invoke
        // external tools and must not hold an active backend pass while doing so.
        for (const FScenePrimitive* Primitive : VisiblePrimitives)
        {
            if (!Primitive
                || (Primitive->bHasBounds && !View.IntersectsSphere(Primitive->BoundsCenter, Primitive->BoundsRadius)))
            {
                continue;
            }

            FindOrCreateProgram(Context, *Primitive);
        }

        Context.Pass.SetClearColor(View.BackgroundColor);
        Context.Pass.Begin(Context.Target, View.ViewRect);
        Context.Pass.Clear();

        for (const FScenePrimitive* Primitive : VisiblePrimitives)
        {
            if (!Primitive || !Primitive->IsRenderable()
                || (Primitive->bHasBounds && !View.IntersectsSphere(Primitive->BoundsCenter, Primitive->BoundsRadius)))
                continue;

            FShaderProgram* Program = FindOrCreateProgram(Context, *Primitive);
            if (!Program || !Program->IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[Renderer] Primitive {} has no valid shader program; draw skipped.",
                    Primitive->Id);
                continue;
            }

            Context.Pass.SetPipelineState(Primitive->PipelineState);
            Context.Pass.BindVertexBuffer(*Primitive->VertexBuffer);
            Context.Pass.BindProgram(*Program);

            if (Primitive->ViewProjectionUniform)
                Context.Pass.SetUniform(
                    *Primitive->ViewProjectionUniform,
                    &View.ViewProjectionMatrix,
                    1);

            if (Primitive->WorldTransformUniform)
                Context.Pass.SetUniform(
                    *Primitive->WorldTransformUniform,
                    Primitive->WorldTransform,
                    1);

            if (Primitive->BaseColorSampler && Primitive->BaseColorTexture
                && Primitive->BaseColorTexture->IsValid())
            {
                Context.Pass.BindTexture(
                    0,
                    *Primitive->BaseColorSampler,
                    *Primitive->BaseColorTexture);
            }

            if (Primitive->IndexCount > 0)
            {
                Context.Pass.BindIndexBuffer(*Primitive->IndexBuffer);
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
