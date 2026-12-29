#include "Renderer/SceneRenderer.h"

#include "Logging/Log.h"
#include "Logging/ConsoleDashboard.h"
#include "Config/ConfigSystem.h"
#include "Misc/Paths.h"
#include "Async/ThreadContext.h"
#include "Async/ThreadPool.h"

#include "Renderer/Scene.h"
#include "RenderCore/DrawList.h"
#include "RenderCore/Texture.h"

#include "Containers/Map.h"

#include <cstdint>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstddef>
#include <latch>
#include <limits>
#include <utility>

namespace
{
    constexpr uint32_t MaxSceneLightsPerView = 32;

    constexpr uint32_t DirectionalShadowMapResolution = 1024;

    FVector3f CrossProduct(const FVector3f& A, const FVector3f& B)
    {
        return FVector3f(
            A.Y * B.Z - A.Z * B.Y,
            A.Z * B.X - A.X * B.Z,
            A.X * B.Y - A.Y * B.X);
    }

    bool BuildDirectionalShadowView(
        const FScene& Scene,
        const FSceneLight& Light,
        FSceneView& OutView)
    {
        OutView = FSceneView{};
        const FVector3f Forward = Light.Direction.GetSafeNormal();
        if (Forward.LengthSquared() <= 1.0e-6f)
            return false;

        const FVector3f WorldUp =
            std::abs(Forward.Z) > 0.95f
                ? FVector3f(0.0f, 1.0f, 0.0f)
                : FVector3f(0.0f, 0.0f, 1.0f);
        const FVector3f Right = CrossProduct(WorldUp, Forward).GetSafeNormal();
        const FVector3f Up = CrossProduct(Forward, Right).GetSafeNormal();
        if (Right.LengthSquared() <= 1.0e-6f
            || Up.LengthSquared() <= 1.0e-6f)
        {
            return false;
        }

        float MinRight = std::numeric_limits<float>::max();
        float MaxRight = std::numeric_limits<float>::lowest();
        float MinUp = std::numeric_limits<float>::max();
        float MaxUp = std::numeric_limits<float>::lowest();
        float MinForward = std::numeric_limits<float>::max();
        float MaxForward = std::numeric_limits<float>::lowest();
        bool bHasBounds = false;

        for (uint32_t Index = 0; Index < Scene.GetPrimitiveCount(); ++Index)
        {
            const FScenePrimitive* Primitive = Scene.GetPrimitiveAt(Index);
            if (!Primitive || !Primitive->bHasBounds)
                continue;

            const FVector3f Center(
                Primitive->BoundsCenter[0],
                Primitive->BoundsCenter[1],
                Primitive->BoundsCenter[2]);
            const float Radius = std::isfinite(Primitive->BoundsRadius)
                ? std::max(0.0f, Primitive->BoundsRadius) : 0.0f;
            const float RightCenter = FVector3f::DotProduct(Center, Right);
            const float UpCenter = FVector3f::DotProduct(Center, Up);
            const float ForwardCenter = FVector3f::DotProduct(Center, Forward);

            MinRight = std::min(MinRight, RightCenter - Radius);
            MaxRight = std::max(MaxRight, RightCenter + Radius);
            MinUp = std::min(MinUp, UpCenter - Radius);
            MaxUp = std::max(MaxUp, UpCenter + Radius);
            MinForward = std::min(MinForward, ForwardCenter - Radius);
            MaxForward = std::max(MaxForward, ForwardCenter + Radius);
            bHasBounds = true;
        }

        if (!bHasBounds)
        {
            MinRight = MinUp = MinForward = -10.0f;
            MaxRight = MaxUp = MaxForward = 10.0f;
        }

        const float RightSpan = std::max(1.0f, MaxRight - MinRight);
        const float UpSpan = std::max(1.0f, MaxUp - MinUp);
        const float ForwardSpan = std::max(1.0f, MaxForward - MinForward);
        const float Margin = std::max(0.75f,
            std::max(RightSpan, UpSpan) * 0.035f);

        const float CenterRight = (MinRight + MaxRight) * 0.5f;
        const float CenterUp = (MinUp + MaxUp) * 0.5f;
        const float HalfWidth = RightSpan * 0.5f + Margin;
        const float HalfHeight = UpSpan * 0.5f + Margin;
        const float NearPlane = 0.1f;
        const float FarPlane = ForwardSpan + Margin * 2.0f + NearPlane;

        const FVector3f Origin =
            Right * CenterRight
            + Up * CenterUp
            + Forward * (MinForward - Margin);

        OutView.ViewRect = FIntRect(
            0, 0,
            static_cast<int32_t>(DirectionalShadowMapResolution),
            static_cast<int32_t>(DirectionalShadowMapResolution));
        OutView.VisibilityMask = 0xffffffffu;
        OutView.BackgroundColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        OutView.ViewPosition = Origin;
        OutView.ViewMatrix = FMatrix4x4f{{
            Right.X, Up.X, Forward.X, 0.0f,
            Right.Y, Up.Y, Forward.Y, 0.0f,
            Right.Z, Up.Z, Forward.Z, 0.0f,
            -FVector3f::DotProduct(Origin, Right),
            -FVector3f::DotProduct(Origin, Up),
            -FVector3f::DotProduct(Origin, Forward),
            1.0f
        }};
        OutView.ProjectionMatrix = FMatrix4x4f{{
            1.0f / HalfWidth, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f / HalfHeight, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f / (FarPlane - NearPlane), 0.0f,
            0.0f, 0.0f, -NearPlane / (FarPlane - NearPlane), 1.0f
        }};
        OutView.ViewProjectionMatrix =
            OutView.ViewMatrix * OutView.ProjectionMatrix;
        return true;
    }

    FShaderProgramSourceDesc MakeDirectionalShadowDepthSource()
    {
        FShaderProgramSourceDesc Source;
        const FString EngineDirectory = FConfigSystem::Get().GetEngineDirectory();
        if (EngineDirectory.IsEmpty())
        {
            TELOS_LOG(LogCore, Error,
                "[Renderer] The Engine content directory is unavailable for the directional shadow shader.");
            return Source;
        }

        const FString ShaderDirectory = FPaths::Combine(
            FPaths::Combine(EngineDirectory, FString("Content")),
            FString("Shaders"));
        const FString ShaderPath = FPaths::Combine(
            ShaderDirectory, FString("Renderer/DirectionalShadowDepth.slang"));
        Source.VertexSourcePath = ShaderPath;
        Source.FragmentSourcePath = ShaderPath;
        Source.ShaderSourceIdentity = "Engine/Renderer/DirectionalShadowDepth.slang";
        Source.WorkingDirectory = EngineDirectory;
        Source.IncludeDirectories.Add(ShaderDirectory);
        Source.VertexEntryPoint = FString("VSMain");
        Source.FragmentEntryPoint = FString("PSMain");
        Source.DebugName = FString("RendererDirectionalShadowDepth");
        return Source;
    }

    struct FSceneLightingUniformData
    {
        uint32_t LightCount = 0;
        float PositionType[MaxSceneLightsPerView][4]{};
        float DirectionIntensity[MaxSceneLightsPerView][4]{};
        float ColorRadius[MaxSceneLightsPerView][4]{};
    };

    FSceneLightingUniformData BuildSceneLightingUniformData(const FScene& Scene)
    {
        FSceneLightingUniformData Data;
        // Keep at least the available directional contribution even in scenes
        // with more than the per-view light budget of point lights.
        for (uint32_t TypePass = 0; TypePass < 2
            && Data.LightCount < MaxSceneLightsPerView; ++TypePass)
        {
            const ESceneLightType DesiredType = TypePass == 0
                ? ESceneLightType::Directional : ESceneLightType::Point;
            for (uint32_t Index = 0;
                Index < Scene.GetLightCount() && Data.LightCount < MaxSceneLightsPerView;
                ++Index)
            {
                const FSceneLight* Light = Scene.GetLightAt(Index);
                if (!Light || !Light->bEnabled || Light->Intensity <= 0.0f
                    || Light->Type != DesiredType)
                {
                    continue;
                }

                const uint32_t Slot = Data.LightCount++;
                FVector3f Direction = Light->Direction.GetSafeNormal();
                if (Direction.LengthSquared() <= 1.0e-6f)
                    Direction = FVector3f(-1.0f, 0.0f, -0.25f).GetSafeNormal();

                Data.PositionType[Slot][0] = Light->Position.X;
                Data.PositionType[Slot][1] = Light->Position.Y;
                Data.PositionType[Slot][2] = Light->Position.Z;
                Data.PositionType[Slot][3] =
                    Light->Type == ESceneLightType::Point ? 1.0f : 0.0f;

                Data.DirectionIntensity[Slot][0] = Direction.X;
                Data.DirectionIntensity[Slot][1] = Direction.Y;
                Data.DirectionIntensity[Slot][2] = Direction.Z;
                Data.DirectionIntensity[Slot][3] = Light->Intensity;

                Data.ColorRadius[Slot][0] = Light->Color.X;
                Data.ColorRadius[Slot][1] = Light->Color.Y;
                Data.ColorRadius[Slot][2] = Light->Color.Z;
                Data.ColorRadius[Slot][3] = Light->Radius;
            }
        }
        return Data;
    }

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
            && A.ComputeSourcePath == B.ComputeSourcePath
            && A.VertexSource == B.VertexSource
            && A.FragmentSource == B.FragmentSource
            && A.ComputeSource == B.ComputeSource
            && A.VertexEntryPoint == B.VertexEntryPoint
            && A.FragmentEntryPoint == B.FragmentEntryPoint
            && A.ComputeEntryPoint == B.ComputeEntryPoint
            && A.ShaderSourceIdentity == B.ShaderSourceIdentity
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
        TArray<TArray<const FScenePrimitive*>>& TaskResults,
        TArray<const FScenePrimitive*>& OutPrimitives)
    {
        auto GatherSerial = [&]()
        {
            Scene.GatherVisiblePrimitives(View.VisibilityMask, OutPrimitives);

            // Compact rejected entries in one forward pass. RemoveAt() shifts the
            // tail on every rejection and can turn a heavily-culled serial gather
            // into quadratic work.
            int32_t WriteIndex = 0;
            for (int32_t ReadIndex = 0; ReadIndex < OutPrimitives.Num(); ++ReadIndex)
            {
                const FScenePrimitive* Primitive = OutPrimitives[ReadIndex];
                if (!Primitive || (Primitive->bHasBounds
                    && !View.IntersectsSphere(Primitive->BoundsCenter, Primitive->BoundsRadius)))
                {
                    continue;
                }

                if (WriteIndex != ReadIndex)
                    OutPrimitives[WriteIndex] = Primitive;
                ++WriteIndex;
            }
            OutPrimitives.SetNum(WriteIndex);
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
        if (TaskCount < 2)
        {
            GatherSerial();
            return;
        }
        const uint32_t ChunkSize = (PrimitiveCount + TaskCount - 1) / TaskCount;

        // Retain the maximum number of worker result arrays reached so shrinking
        // scenes do not destroy their per-worker backing allocations.
        if (TaskResults.Num() < static_cast<int32_t>(TaskCount))
            TaskResults.SetNum(static_cast<int32_t>(TaskCount));
        for (uint32_t TaskIndex = 0; TaskIndex < TaskCount; ++TaskIndex)
            TaskResults[static_cast<int32_t>(TaskIndex)].Empty();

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
        for (uint32_t TaskIndex = 0; TaskIndex < TaskCount; ++TaskIndex)
        {
            const TArray<const FScenePrimitive*>& LocalResults =
                TaskResults[static_cast<int32_t>(TaskIndex)];
            for (const FScenePrimitive* Primitive : LocalResults)
                OutPrimitives.Add(Primitive);
        }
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
            || A.IndirectArguments.Get() != B.IndirectArguments.Get()
            || A.IndirectDrawCount != B.IndirectDrawCount
            || A.IndirectDrawCount != 0 || B.IndirectDrawCount != 0
            || A.IndexCount != B.IndexCount
            || A.FirstIndex != B.FirstIndex
            || A.VertexOffset != B.VertexOffset
            || A.VertexCount != B.VertexCount
            || A.FirstVertex != B.FirstVertex
            || !AreUniformBindingsEqual(
                A.ViewProjectionUniformOverride, B.ViewProjectionUniformOverride)
            || (A.Material.Get() != B.Material.Get()
                && (!A.Material.IsValid() || !B.Material.IsValid()
                    || !A.Material->HasSameParameters(*B.Material)))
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
        FShaderProgram& Program,
        const TSharedPtr<FShaderProgram>& ProgramOwner,
        const FShaderUniform* TimeUniform,
        const FShaderUniform* InstanceTransformsUniform,
        const FMatrix4x4f* InstanceTransforms,
        uint16_t InstanceCount,
        const FShaderUniform* ViewProjectionUniform,
        const FShaderUniform* ViewPositionUniform,
        const FShaderUniform* LightCountUniform,
        const FShaderUniform* LightPositionTypeUniform,
        const FShaderUniform* LightDirectionIntensityUniform,
        const FShaderUniform* LightColorRadiusUniform,
        const FShaderUniform* DirectionalShadowViewProjectionUniform,
        const FShaderUniform* HasDirectionalShadowUniform,
        const FShaderUniform* DirectionalShadowMapUniform,
        const FSceneLightingUniformData& Lighting,
        FTexture* DirectionalShadowMap,
        const FMatrix4x4f& DirectionalShadowViewProjection,
        bool bHasDirectionalShadow,
        FDrawPacket& Packet)
    {
        // RenderCore builds the shared geometry/material/resource portion. Scene
        // rendering adds only view- and object-specific data below.
        if (!Primitive.BuildDrawPacket(Program, Packet, ProgramOwner))
            return;

        Packet.InstanceCount = InstanceCount;

        if (Primitive.IndirectDrawCount != 0
            && Primitive.TileVisibilityProgram.IsValid())
        {
            Packet.TileCullViewProjection = View.ViewProjectionMatrix;
            Packet.TileCullWorld = Primitive.CachedWorldMatrix;
        }

        if (TimeUniform)
            Packet.SetUniform(*TimeUniform, ElapsedTime, 1);

        if (ViewPositionUniform)
        {
            const float ViewPosition[4] = {
                View.ViewPosition.X, View.ViewPosition.Y, View.ViewPosition.Z, 1.0f
            };
            Packet.SetUniformData(
                *ViewPositionUniform, ViewPosition, sizeof(ViewPosition), 1, true);
        }
        if (LightCountUniform)
            Packet.SetUniform(*LightCountUniform, Lighting.LightCount, 1);
        // Upload only the active prefix. The shader clamps its loop against
        // u_lightCount, so inactive array elements never need per-draw packet copies.
        if (Lighting.LightCount > 0)
        {
            const uint16_t ActiveLightCount =
                static_cast<uint16_t>(Lighting.LightCount);
            const uint32_t ActiveArraySize =
                sizeof(float) * 4u * Lighting.LightCount;
            if (LightPositionTypeUniform)
                Packet.SetUniformData(
                    *LightPositionTypeUniform, Lighting.PositionType,
                    ActiveArraySize, ActiveLightCount, true);
            if (LightDirectionIntensityUniform)
                Packet.SetUniformData(
                    *LightDirectionIntensityUniform, Lighting.DirectionIntensity,
                    ActiveArraySize, ActiveLightCount, true);
            if (LightColorRadiusUniform)
                Packet.SetUniformData(
                    *LightColorRadiusUniform, Lighting.ColorRadius,
                    ActiveArraySize, ActiveLightCount, true);
        }

        // Only shaders that declare the shadow contract receive this texture.
        if (DirectionalShadowMap
            && DirectionalShadowMap->IsValid()
            && DirectionalShadowMapUniform
            && DirectionalShadowMapUniform->IsValid())
        {
            Packet.MaterializeBorrowedTextureBindings();
            Packet.AddBorrowedTextureBinding(
                0, *DirectionalShadowMapUniform, *DirectionalShadowMap);
            if (DirectionalShadowViewProjectionUniform)
                Packet.SetUniform(
                    *DirectionalShadowViewProjectionUniform,
                    DirectionalShadowViewProjection, 1);
            if (HasDirectionalShadowUniform)
            {
                const uint32_t HasShadow = bHasDirectionalShadow ? 1u : 0u;
                Packet.SetUniform(*HasDirectionalShadowUniform, HasShadow, 1);
            }
        }

        // u_viewProjection is a renderer-owned scene semantic. Bind it whenever
        // the shader declares it; ordinary mesh components do not need to know
        // the uniform name or construct a placeholder handle.
        const FShaderUniform* EffectiveViewProjectionUniform =
            ViewProjectionUniform && ViewProjectionUniform->IsValid()
                ? ViewProjectionUniform : nullptr;

        // Low-level primitives may explicitly override the conventional name for
        // custom shaders. Resolve that name against the current program when possible.
        if (Primitive.ViewProjectionUniformOverride.IsValid())
        {
            const FShaderUniform* OverrideUniform = nullptr;
            if (Packet.GetProgram())
                OverrideUniform = Packet.GetProgram()->FindUniformBinding(
                    Primitive.ViewProjectionUniformOverride.GetDesc().Name.CStr());

            EffectiveViewProjectionUniform =
                OverrideUniform && OverrideUniform->IsValid()
                    ? OverrideUniform : &Primitive.ViewProjectionUniformOverride;
        }

        if (EffectiveViewProjectionUniform)
            Packet.SetUniform(
                *EffectiveViewProjectionUniform, View.ViewProjectionMatrix, 1);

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
                    InstanceCount,
                    true);
            }
        }
        else if (Primitive.WorldTransformUniform.IsValid())
        {
            Packet.SetUniform(Primitive.WorldTransformUniform, Primitive.CachedWorldMatrix, 1);
        }
    }

}

bool FSceneRenderer::EnsureDirectionalShadowFallbackTexture(FRenderDevice& Device)
{
    if (DirectionalShadowFallbackTexture.IsValid())
        return DirectionalShadowFallbackDevice == &Device;

    if (bDirectionalShadowFallbackInitializationAttempted)
        return false;
    bDirectionalShadowFallbackInitializationAttempted = true;

    TUniquePtr<FTexture> Fallback = MakeUnique<FTexture>();
    FTextureDesc Desc;
    Desc.Width = 1;
    Desc.Height = 1;
    Desc.Depth = 1;
    Desc.NumMips = 1;
    Desc.Format = EPixelFormat::RGBA8;
    if (!Fallback.IsValid() || !Fallback->Create(Device, Desc))
    {
        TELOS_LOG(LogCore, Warning,
            "[Renderer] Could not create the fallback directional shadow texture; shadow-aware materials may not render.");
        return false;
    }

    constexpr uint8_t WhitePixel[4] = {255, 255, 255, 255};
    if (!Fallback->Update(
            0, 0, 0, 1, 1, WhitePixel,
            static_cast<uint32_t>(sizeof(WhitePixel))))
    {
        TELOS_LOG(LogCore, Warning,
            "[Renderer] Could not initialize the fallback directional shadow texture.");
        return false;
    }

    DirectionalShadowFallbackTexture = eastl::move(Fallback);
    DirectionalShadowFallbackDevice = &Device;
    return true;
}

FSceneRenderer::~FSceneRenderer() = default;

FShaderProgram* FSceneRenderer::FindOrCreateProgram(
    FSceneRenderContext& Context,
    const FScenePrimitive& Primitive,
    const TSharedPtr<FShaderProgram>*& OutProgramOwner)
{
    OutProgramOwner = nullptr;

    if (Primitive.Material.IsValid())
    {
        const TSharedPtr<FShaderProgram>& MaterialProgram =
            Primitive.Material->GetProgram();
        if (MaterialProgram.IsValid() && MaterialProgram->IsValid())
        {
            OutProgramOwner = &MaterialProgram;
            return MaterialProgram.Get();
        }
    }

    if (Primitive.Program.IsValid() && Primitive.Program->IsValid())
    {
        OutProgramOwner = &Primitive.Program;
        return Primitive.Program.Get();
    }

    const bool bHasMaterialSource = Primitive.Material.IsValid()
        && Primitive.Material->GetShaderSource().IsGraphics();
    static const FShaderProgramSourceDesc EmptyShaderSource;
    const FShaderProgramSourceDesc& LegacySource = Primitive.ShaderSource.IsValid()
        ? *Primitive.ShaderSource
        : EmptyShaderSource;
    const FShaderProgramSourceDesc& Source = bHasMaterialSource
        ? Primitive.Material->GetShaderSource()
        : LegacySource;
    const uint64_t SourceHash = bHasMaterialSource
        ? Primitive.Material->GetShaderSourceHash()
        : 0;

    if (!Context.ShaderPrograms)
        return nullptr;

    FRenderDevice* Device = Context.Target.GetRenderDevice();
    if (!Device)
        return nullptr;

    ++ProgramCacheClock;
    if (ProgramCacheClock == 0)
        ++ProgramCacheClock;

    for (FCachedProgram& Cached : CachedPrograms)
    {
        const bool bSameSource = bHasMaterialSource
            ? Cached.bUsesMaterialSourceHash && Cached.SourceHash == SourceHash
            : !Cached.bUsesMaterialSourceHash && AreShaderSourcesEqual(Cached.SourceDesc, Source);
        if (!bSameSource)
            continue;

        Cached.LastUsed = ProgramCacheClock;
        // Retain failed compiles too, so an unchanged broken source does not
        // repeatedly launch the external compiler every frame.
        if (!Cached.Program.IsValid() || !Cached.Program->IsValid())
            return nullptr;

        OutProgramOwner = &Cached.Program;
        return Cached.Program.Get();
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
    Cached.SourceDesc = Source;
    Cached.SourceHash = SourceHash;
    Cached.bUsesMaterialSourceHash = bHasMaterialSource;
    Cached.LastUsed = ProgramCacheClock;
    Cached.Program = MakeShared<FShaderProgram>();

    if (!Context.ShaderPrograms->CreateProgram(
        *Device, Source, *Cached.Program))
    {
        TELOS_LOG(LogCore, Warning,
            "[Renderer] Failed to create shader program '{}'.",
            Source.DebugName.CStr());
        return nullptr;
    }

    OutProgramOwner = &Cached.Program;
    return Cached.Program.Get();
}


bool FSceneRenderer::PrepareDirectionalShadowPass(
    FSceneRenderContext& Context,
    const FSceneViewFamily& ViewFamily,
    FRenderTargetResource*& OutShadowTarget)
{
    FThreadContext::CheckRenderThread("FSceneRenderer::PrepareDirectionalShadowPass");
    OutShadowTarget = nullptr;
    bPreparedDirectionalShadow = false;
    bPreparedDirectionalShadowHasLight = false;
    PreparedDirectionalShadowSceneId = 0;

    if (!ViewFamily.IsValid() || ViewFamily.Views.IsEmpty()
        || !Context.Target.GetRenderDevice())
    {
        return false;
    }

    const FSceneLight* ShadowLight = nullptr;
    for (uint32_t Index = 0;
        Index < ViewFamily.Scene->GetLightCount(); ++Index)
    {
        const FSceneLight* Light = ViewFamily.Scene->GetLightAt(Index);
        if (Light && Light->bEnabled && Light->Intensity > 0.0f
            && Light->Type == ESceneLightType::Directional)
        {
            ShadowLight = Light;
            break;
        }
    }

    FRenderDevice* Device = Context.Target.GetRenderDevice();
    if (DirectionalShadowTarget.IsValid()
        && DirectionalShadowTarget->GetRenderDevice() != Device)
    {
        DirectionalShadowTarget.Reset();
        DirectionalShadowProgram.Reset();
        DirectionalShadowViewProjectionUniform.Destroy();
        DirectionalShadowWorldTransformUniform.Destroy();
        bDirectionalShadowProgramInitializationAttempted = false;
    }
    if (DirectionalShadowFallbackDevice != Device)
    {
        DirectionalShadowFallbackTexture.Reset();
        DirectionalShadowFallbackDevice = Device;
        bDirectionalShadowFallbackInitializationAttempted = false;
        bDirectionalShadowTargetCreationFailed = false;
    }

    // Unlit scenes and benchmarks do not allocate a shadow target. If this
    // renderer already owns one, keep clearing it so shadow-aware materials
    // remain correctly bound while a directional light is temporarily disabled.
    if (!ShadowLight && !DirectionalShadowTarget.IsValid())
        return true;

    // A failed sampleable-depth allocation is a permanent capability failure
    // for this device. Keep rendering the scene without shadows instead of
    // retrying the same allocation and logging every frame.
    if (bDirectionalShadowTargetCreationFailed)
        return true;

    if (!DirectionalShadowTarget.IsValid())
    {
        DirectionalShadowTarget = MakeUnique<FRenderTargetResource>();
        FRenderTargetResourceDesc TargetDesc;
        TargetDesc.Width = DirectionalShadowMapResolution;
        TargetDesc.Height = DirectionalShadowMapResolution;
        TargetDesc.ColorFormat = EPixelFormat::Unknown;
        TargetDesc.DepthFormat = EPixelFormat::D32Float;
        TargetDesc.bSampleableDepth = true;
        TargetDesc.bWindow = false;
        if (!DirectionalShadowTarget->Create(*Device, TargetDesc)
            || !DirectionalShadowTarget->GetDepthTexture()
            || !DirectionalShadowTarget->GetDepthTexture()->IsValid())
        {
            TELOS_LOG(LogCore, Warning,
                "[Renderer] Could not create the sampleable directional shadow depth target; continuing without directional shadows.");
            DirectionalShadowTarget.Reset();
            bDirectionalShadowTargetCreationFailed = true;
            // Shadow maps are optional. The scene pass remains valid and will
            // bind a white fallback texture with u_hasDirectionalShadow = 0.
            return true;
        }
    }

    PreparedDirectionalShadowView = FSceneView{};
    PreparedDirectionalShadowView.ViewRect = DirectionalShadowTarget->GetRect();
    PreparedDirectionalShadowView.VisibilityMask = 0xffffffffu;
    PreparedDirectionalShadowView.ViewProjectionMatrix = FMatrix4x4f::Identity();

    if (ShadowLight
        && BuildDirectionalShadowView(
            *ViewFamily.Scene, *ShadowLight, PreparedDirectionalShadowView))
    {
        if (!bDirectionalShadowProgramInitializationAttempted
            && Context.ShaderPrograms)
        {
            bDirectionalShadowProgramInitializationAttempted = true;
            TSharedPtr<FShaderProgram> Program = MakeShared<FShaderProgram>();
            const FShaderProgramSourceDesc Source =
                MakeDirectionalShadowDepthSource();
            if (Program.IsValid()
                && Context.ShaderPrograms->CreateProgram(*Device, Source, *Program))
            {
                FShaderUniform* ViewProjection =
                    Program->FindUniformBinding("u_shadowViewProjection");
                FShaderUniform* WorldTransform =
                    Program->FindUniformBinding("u_shadowWorldTransform");
                if (ViewProjection && WorldTransform)
                {
                    DirectionalShadowViewProjectionUniform = *ViewProjection;
                    DirectionalShadowWorldTransformUniform = *WorldTransform;
                    DirectionalShadowProgram = Program;
                }
            }

            if (!DirectionalShadowProgram.IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[Renderer] Directional shadow depth shader is unavailable; the depth target will be cleared and shadowing disabled.");
            }
        }

        bPreparedDirectionalShadowHasLight =
            DirectionalShadowProgram.IsValid()
            && DirectionalShadowViewProjectionUniform.IsValid()
            && DirectionalShadowWorldTransformUniform.IsValid();
    }

    PreparedDirectionalShadowSceneId = ViewFamily.Scene->GetInstanceId();
    bPreparedDirectionalShadow = true;
    OutShadowTarget = DirectionalShadowTarget.Get();
    return true;
}

bool FSceneRenderer::RenderDirectionalShadowPass(
    FSceneRenderContext& Context,
    const FSceneViewFamily& ViewFamily,
    FRDGPassContext& PassContext,
    FRDGTextureRef ShadowDepth)
{
    FThreadContext::CheckRenderThread("FSceneRenderer::RenderDirectionalShadowPass");

    if (!bPreparedDirectionalShadow || !DirectionalShadowTarget.IsValid()
        || Context.Target.GetRenderDevice() != DirectionalShadowTarget->GetRenderDevice()
        || !ViewFamily.Scene
        || PreparedDirectionalShadowSceneId != ViewFamily.Scene->GetInstanceId()
        || !ShadowDepth
        || PassContext.GetRenderTargetResource(ShadowDepth) != DirectionalShadowTarget.Get()
        || !PassContext.GetTexture(ShadowDepth))
    {
        return false;
    }

    ShadowDrawList.Clear();
    ShadowVisiblePrimitives.Empty();

    if (bPreparedDirectionalShadowHasLight
        && DirectionalShadowProgram.IsValid())
    {
        ViewFamily.Scene->GatherVisiblePrimitives(
            PreparedDirectionalShadowView.VisibilityMask, ShadowVisiblePrimitives);

        FRenderPipelineState ShadowPipelineState;
        ShadowPipelineState.CullMode = ERenderCullMode::None;
        ShadowPipelineState.bDepthTest = true;
        ShadowPipelineState.bDepthWrite = true;
        ShadowPipelineState.DepthCompare = ERenderDepthCompare::LessEqual;
        ShadowPipelineState.bDepthBiasEnabled = true;
        ShadowPipelineState.DepthBiasConstant = 1.0f;
        ShadowPipelineState.DepthBiasSlope = 1.5f;

        for (const FScenePrimitive* Primitive : ShadowVisiblePrimitives)
        {
            if (!Primitive || !Primitive->IsRenderable()
                || Primitive->IndirectDrawCount != 0
                || (Primitive->bHasBounds
                    && !PreparedDirectionalShadowView.IntersectsSphere(
                        Primitive->BoundsCenter, Primitive->BoundsRadius)))
            {
                continue;
            }

            const FRenderPipelineState& MaterialState =
                Primitive->Material.IsValid()
                    ? Primitive->Material->GetPipelineState()
                    : Primitive->PipelineState;
            bool bBlended = MaterialState.bBlendEnabled
                || MaterialState.bAlphaToCoverage;
            for (const FRenderBlendAttachmentState& Blend : MaterialState.ColorBlendStates)
                bBlended = bBlended || Blend.bEnabled;
            if (bBlended)
                continue;

            if (!Primitive->VertexBuffer.IsValid()
                || !Primitive->VertexBuffer->IsValid()
                || (Primitive->IndexCount > 0
                    && (!Primitive->IndexBuffer.IsValid()
                        || !Primitive->IndexBuffer->IsValid()))
                || (Primitive->IndexCount == 0 && Primitive->VertexCount == 0))
            {
                continue;
            }

            FDrawPacket& Packet = ShadowDrawList.AddPacket();
            Packet.Program = DirectionalShadowProgram;
            Packet.BorrowVertexBuffer(Primitive->VertexBuffer);
            if (Primitive->IndexCount > 0)
            {
                Packet.bIndexed = true;
                Packet.BorrowIndexBuffer(Primitive->IndexBuffer);
                Packet.IndexCount = Primitive->IndexCount;
                Packet.FirstIndex = Primitive->FirstIndex;
                Packet.VertexOffset = Primitive->VertexOffset;
            }
            else
            {
                Packet.VertexCount = Primitive->VertexCount;
                Packet.FirstVertex = Primitive->FirstVertex;
            }

            Packet.InstanceCount = 1;
            Packet.PipelineState = ShadowPipelineState;
            Packet.SetUniform(
                DirectionalShadowViewProjectionUniform,
                PreparedDirectionalShadowView.ViewProjectionMatrix, 1);
            Packet.SetUniform(
                DirectionalShadowWorldTransformUniform,
                Primitive->CachedWorldMatrix, 1);
        }
    }

    FRenderPass* ActivePass = PassContext.BeginRenderPass(
        ShadowDepth, PreparedDirectionalShadowView.ViewRect, true);
    if (!ActivePass)
    {
        ShadowDrawList.Clear();
        return false;
    }

    ShadowEmitState.Reset();
    if (!ShadowDrawList.IsEmpty())
        ShadowDrawList.Emit(*ActivePass, ShadowEmitState);
    const bool bEnded = PassContext.EndRenderPass();
    ShadowDrawList.Clear();
    return bEnded;
}

bool FSceneRenderer::RenderViewFamily(
    FSceneRenderContext& Context,
    const FSceneViewFamily& ViewFamily,
    FRDGPassContext& PassContext,
    FRDGTextureRef ColorOutput,
    FRDGTextureRef DirectionalShadowDepth)
{
    FThreadContext::CheckRenderThread("FSceneRenderer::RenderViewFamily");

    if (!ViewFamily.IsValid() || ViewFamily.RenderTarget != &Context.Target || !ViewFamily.Scene
        || !ColorOutput || PassContext.GetRenderTargetResource(ColorOutput) != &Context.Target)
        return false;

    bool bRenderedAnyView = false;

    // Scene shaders use the same absolute timestamp sampled for this frame.
    // Wrap at the float uniform boundary to retain precision after long sessions.
    const float ElapsedTimeSeconds = std::isfinite(Context.TimeSeconds)
        ? static_cast<float>(std::fmod(std::max(0.0, Context.TimeSeconds), 4096.0))
        : 0.0f;

    // Keep renderer profiling cheap and bounded: one sampled frame per 120
    // view-family submissions, with no clock reads or packet scans otherwise.
    const bool bCapturePerformance = (++PerformanceDiagnosticFrame % 120u) == 1u;
    using FPerformanceClock = std::chrono::steady_clock;
    const auto FrameStart = bCapturePerformance
        ? FPerformanceClock::now() : FPerformanceClock::time_point{};

    const bool bUseSingleViewCache = ViewFamily.Views.Num() == 1;
    if (!bUseSingleViewCache)
        bHasPreparedView = false;

    for (const FSceneView& View : ViewFamily.Views)
    {
        if (!View.IsValid())
        {
            bHasPreparedView = false;
            continue;
        }

        SceneProgramBindings.Empty();
        const FSceneLightingUniformData Lighting =
            BuildSceneLightingUniformData(*ViewFamily.Scene);
        FTexture* DirectionalShadowMap = DirectionalShadowDepth
            ? PassContext.GetTexture(DirectionalShadowDepth) : nullptr;
        bool bProgramsUnchanged = bHasPreparedView
            && PreparedProgramResourceGenerations.Num() == ResolvedProgramOwners.Num()
            && PreparedProgramParameterVersions.Num() == ResolvedProgramOwners.Num();
        for (int32_t OwnerIndex = 0;
            bProgramsUnchanged && OwnerIndex < ResolvedProgramOwners.Num();
            ++OwnerIndex)
        {
            const TSharedPtr<FShaderProgram>& ProgramOwner = ResolvedProgramOwners[OwnerIndex];
            bProgramsUnchanged = ProgramOwner.IsValid() && ProgramOwner->IsValid()
                && ProgramOwner->GetResourceGeneration()
                    == PreparedProgramResourceGenerations[OwnerIndex]
                && ProgramOwner->GetParameterVersion()
                    == PreparedProgramParameterVersions[OwnerIndex];
        }

        bool bSameView = bHasPreparedView
            && PreparedViewRect == View.ViewRect
            && PreparedVisibilityMask == View.VisibilityMask;
        const float* CurrentViewProjection = View.ViewProjectionMatrix.GetData();
        const float* PreviousViewProjection = PreparedViewProjectionMatrix.GetData();
        for (uint32_t MatrixIndex = 0;
            bSameView && MatrixIndex < 16;
            ++MatrixIndex)
        {
            bSameView = CurrentViewProjection[MatrixIndex]
                == PreviousViewProjection[MatrixIndex];
        }

        const bool bReusePreparedView = bUseSingleViewCache
            && bHasPreparedView
            && bProgramsUnchanged
            && bSameView
            && PreparedSceneInstanceId == ViewFamily.Scene->GetInstanceId()
            && PreparedSceneRevision == ViewFamily.Scene->GetRevision()
            && PreparedRenderDevice == Context.Target.GetRenderDevice()
            && PreparedShaderPrograms == Context.ShaderPrograms;

        uint32_t ResolvedProgramCount = 0;
        int32_t ReorderablePrimitiveCount = 0;
        FPerformanceClock::time_point GatherStart{};
        FPerformanceClock::time_point GatherEnd{};
        FPerformanceClock::time_point ProgramResolveStart{};
        FPerformanceClock::time_point ProgramResolveEnd{};
        FPerformanceClock::time_point SortEnd{};

        if (bReusePreparedView)
        {
            ResolvedProgramCount = PreparedResolvedProgramCount;
            ReorderablePrimitiveCount = PreparedReorderablePrimitiveCount;
            if (bCapturePerformance)
            {
                const auto Now = FPerformanceClock::now();
                GatherStart = Now;
                GatherEnd = Now;
                ProgramResolveStart = Now;
                ProgramResolveEnd = Now;
                SortEnd = Now;
            }
        }
        else
        {
            bHasPreparedView = false;
            VisiblePrimitives.Empty();
            ResolvedPrograms.Empty();
            const auto LocalGatherStart = bCapturePerformance
                ? FPerformanceClock::now() : FPerformanceClock::time_point{};
            GatherVisiblePrimitivesParallel(
                *ViewFamily.Scene, View, GatherTaskResults, VisiblePrimitives);
            const auto LocalGatherEnd = bCapturePerformance
                ? FPerformanceClock::now() : FPerformanceClock::time_point{};
            if (bCapturePerformance)
            {
                GatherStart = LocalGatherStart;
                GatherEnd = LocalGatherEnd;
            }

            ResolvedPrograms.SetNum(VisiblePrimitives.Num());
            ResolvedProgramOwnerIndices.SetNum(VisiblePrimitives.Num());
            for (int32_t Index = 0; Index < ResolvedProgramOwnerIndices.Num(); ++Index)
                ResolvedProgramOwnerIndices[Index] = -1;
            ResolvedProgramOwners.Empty();
            ResolvedProgramOwnerLookup.Empty();

            const auto LocalProgramResolveStart = bCapturePerformance
                ? FPerformanceClock::now() : FPerformanceClock::time_point{};
            for (int32_t PrimitiveIndex = 0;
                PrimitiveIndex < VisiblePrimitives.Num();
                ++PrimitiveIndex)
            {
                const FScenePrimitive* Primitive = VisiblePrimitives[PrimitiveIndex];
                const TSharedPtr<FShaderProgram>* ProgramOwner = nullptr;
                FShaderProgram* Program = Primitive
                    ? FindOrCreateProgram(Context, *Primitive, ProgramOwner)
                    : nullptr;
                ResolvedPrograms[PrimitiveIndex] = Program;
                if (!Program || !Program->IsValid() || !ProgramOwner
                    || ProgramOwner->Get() != Program)
                {
                    continue;
                }

                int32_t* OwnerIndex = ResolvedProgramOwnerLookup.Find(Program);
                if (!OwnerIndex)
                {
                    const int32_t NewOwnerIndex = ResolvedProgramOwners.Num();
                    ResolvedProgramOwners.Add(*ProgramOwner);
                    ResolvedProgramOwnerLookup.Add(Program, NewOwnerIndex);
                    OwnerIndex = ResolvedProgramOwnerLookup.Find(Program);
                }
                ResolvedProgramOwnerIndices[PrimitiveIndex] = *OwnerIndex;
                ++ResolvedProgramCount;
            }
            const auto LocalProgramResolveEnd = bCapturePerformance
                ? FPerformanceClock::now() : FPerformanceClock::time_point{};
            if (bCapturePerformance)
            {
                ProgramResolveStart = LocalProgramResolveStart;
                ProgramResolveEnd = LocalProgramResolveEnd;
            }

            ScenePrimitiveOrder.Empty();
            OrderedPrimitiveIndices.Empty();
            SceneSortEntries.Empty();
            SceneSortEntries.Reserve(VisiblePrimitives.Num());
            ProgramSortGenerations.Empty();
            for (int32_t PrimitiveIndex = 0;
                PrimitiveIndex < VisiblePrimitives.Num();
                ++PrimitiveIndex)
            {
                const FScenePrimitive* Primitive = VisiblePrimitives[PrimitiveIndex];
                FShaderProgram* Program = ResolvedPrograms[PrimitiveIndex];
                if (!Primitive || !Program || !Program->IsValid())
                    continue;

                if (IsScenePipelineStateReorderable(Primitive->PipelineState))
                {
                    const FShaderProgram* ProgramPtr = Program;
                    uint64_t* Generation = ProgramSortGenerations.Find(ProgramPtr);
                    if (!Generation)
                    {
                        ProgramSortGenerations.Add(
                            ProgramPtr, Program->GetResourceGeneration());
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

            std::sort(SceneSortEntries.begin(), SceneSortEntries.end(),
                [](const FSceneSortEntry& A, const FSceneSortEntry& B)
                {
                    return A.Key != B.Key ? A.Key < B.Key : A.Index < B.Index;
                });
            ScenePrimitiveOrder.Reserve(VisiblePrimitives.Num());
            for (const FSceneSortEntry& Entry : SceneSortEntries)
                ScenePrimitiveOrder.Add(Entry.Index);
            ReorderablePrimitiveCount = ScenePrimitiveOrder.Num();
            for (int32_t PrimitiveIndex : OrderedPrimitiveIndices)
                ScenePrimitiveOrder.Add(PrimitiveIndex);

            if (bCapturePerformance)
                SortEnd = FPerformanceClock::now();

            if (bUseSingleViewCache)
            {
                bHasPreparedView = true;
                PreparedSceneInstanceId = ViewFamily.Scene->GetInstanceId();
                PreparedSceneRevision = ViewFamily.Scene->GetRevision();
                PreparedRenderDevice = Context.Target.GetRenderDevice();
                PreparedShaderPrograms = Context.ShaderPrograms;
                PreparedViewRect = View.ViewRect;
                PreparedVisibilityMask = View.VisibilityMask;
                PreparedViewProjectionMatrix = View.ViewProjectionMatrix;
                PreparedResolvedProgramCount = ResolvedProgramCount;
                PreparedReorderablePrimitiveCount = ReorderablePrimitiveCount;

                PreparedProgramResourceGenerations.SetNum(ResolvedProgramOwners.Num());
                PreparedProgramParameterVersions.SetNum(ResolvedProgramOwners.Num());
                for (int32_t OwnerIndex = 0;
                    OwnerIndex < ResolvedProgramOwners.Num();
                    ++OwnerIndex)
                {
                    const TSharedPtr<FShaderProgram>& ProgramOwner =
                        ResolvedProgramOwners[OwnerIndex];
                    PreparedProgramResourceGenerations[OwnerIndex] =
                        ProgramOwner.IsValid() ? ProgramOwner->GetResourceGeneration() : 0;
                    PreparedProgramParameterVersions[OwnerIndex] =
                        ProgramOwner.IsValid() ? ProgramOwner->GetParameterVersion() : 0;
                }
            }
        }

        // Build the draw list before Begin(): indirect-buffer transitions must
        // be recorded outside the active graphics render pass.
        // Build packets in the sorted opaque prefix followed by the untouched
        // submission order for non-reorderable primitives.
        const auto PacketBuildStart = bCapturePerformance
            ? FPerformanceClock::now() : FPerformanceClock::time_point{};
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
                Entry.ViewPositionUniform = Program->FindUniformBinding("u_viewPosition");
                Entry.LightCountUniform = Program->FindUniformBinding("u_lightCount");
                Entry.LightPositionTypeUniform = Program->FindUniformBinding("u_lightPositionType");
                Entry.LightDirectionIntensityUniform =
                    Program->FindUniformBinding("u_lightDirectionIntensity");
                Entry.LightColorRadiusUniform = Program->FindUniformBinding("u_lightColorRadius");
                Entry.DirectionalShadowViewProjectionUniform =
                    Program->FindUniformBinding("u_directionalShadowViewProjection");
                Entry.HasDirectionalShadowUniform =
                    Program->FindUniformBinding("u_hasDirectionalShadow");
                Entry.DirectionalShadowMapUniform =
                    Program->FindTextureBinding("u_directionalShadowMap");
                return &Entry;
            };
        for (int32_t OrderIndex = 0; OrderIndex < ScenePrimitiveOrder.Num();)
        {
            const int32_t VisibleIndex = ScenePrimitiveOrder[OrderIndex];
            const FScenePrimitive* Primitive = VisiblePrimitives[VisibleIndex];
            if (!Primitive)
            {
                ++OrderIndex;
                continue;
            }
            FShaderProgram* Program = ResolvedPrograms[VisibleIndex];
            // Invalid programs are filtered before packet ordering. Keep a
            // defensive guard here without emitting a per-primitive warning.
            if (!Program || !Program->IsValid())
            {
                ++OrderIndex;
                continue;
            }

            const int32_t ProgramOwnerIndex = ResolvedProgramOwnerIndices[VisibleIndex];
            if (!ResolvedProgramOwners.IsValidIndex(ProgramOwnerIndex)
                || ResolvedProgramOwners[ProgramOwnerIndex].Get() != Program)
            {
                ++OrderIndex;
                continue;
            }
            const TSharedPtr<FShaderProgram>& ProgramOwner =
                ResolvedProgramOwners[ProgramOwnerIndex];

            FSceneProgramBindings* ProgramBindings = ResolveSceneProgramBindings(Program);
            if (!DirectionalShadowMap && ProgramBindings
                && ProgramBindings->DirectionalShadowMapUniform
                && ProgramBindings->DirectionalShadowMapUniform->IsValid())
            {
                FRenderDevice* RenderDevice = Context.Target.GetRenderDevice();
                if (RenderDevice
                    && EnsureDirectionalShadowFallbackTexture(*RenderDevice))
                {
                    DirectionalShadowMap = DirectionalShadowFallbackTexture.Get();
                }
            }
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
                    FShaderProgram* CandidateProgram = ResolvedPrograms[CandidateVisibleIndex];
                    if (!Candidate
                        || !CanInstanceScenePrimitives(*Primitive, *Candidate, Program, CandidateProgram))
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

            BuildSceneDrawPacket(*Primitive, View, ElapsedTimeSeconds, *Program, ProgramOwner,
                ProgramBindings ? ProgramBindings->TimeUniform : nullptr,
                InstanceUniform, InstanceTransforms, InstanceCount,
                ProgramBindings ? ProgramBindings->ViewProjectionUniform : nullptr,
                ProgramBindings ? ProgramBindings->ViewPositionUniform : nullptr,
                ProgramBindings ? ProgramBindings->LightCountUniform : nullptr,
                ProgramBindings ? ProgramBindings->LightPositionTypeUniform : nullptr,
                ProgramBindings ? ProgramBindings->LightDirectionIntensityUniform : nullptr,
                ProgramBindings ? ProgramBindings->LightColorRadiusUniform : nullptr,
                ProgramBindings ? ProgramBindings->DirectionalShadowViewProjectionUniform : nullptr,
                ProgramBindings ? ProgramBindings->HasDirectionalShadowUniform : nullptr,
                ProgramBindings ? ProgramBindings->DirectionalShadowMapUniform : nullptr,
                Lighting,
                DirectionalShadowMap,
                PreparedDirectionalShadowView.ViewProjectionMatrix,
                bPreparedDirectionalShadowHasLight,
                DrawList.AddPacket());
            OrderIndex += InstanceCount;
        }
        const auto PacketBuildEnd = bCapturePerformance
            ? FPerformanceClock::now() : FPerformanceClock::time_point{};

        const auto PassSetupStart = bCapturePerformance
            ? FPerformanceClock::now() : FPerformanceClock::time_point{};
        FRenderPass* TargetPass = Context.Target.GetPrimaryPass();
        if (!TargetPass)
        {
            DrawList.Clear();
            return false;
        }
        if (!DrawList.PrepareForPass(*TargetPass))
        {
            TELOS_LOG(LogCore, Warning,
                "[Renderer] Failed to prepare one or more draw-list resources before the render pass.");
        }
        TargetPass->SetClearColor(View.BackgroundColor);
        FRenderPass* ActivePass = PassContext.BeginRenderPass(ColorOutput, View.ViewRect, true);
        if (!ActivePass)
        {
            TELOS_LOG(LogCore, Warning, "[Renderer] RDG failed to begin the scene render pass.");
            DrawList.Clear();
            return false;
        }
        const auto PassSetupEnd = bCapturePerformance
            ? FPerformanceClock::now() : FPerformanceClock::time_point{};

        EmitState.Reset();
        // ScenePrimitiveOrder already sorts the opaque prefix and appends
        // order-dependent primitives in their original order. Preserve that
        // ordering here instead of sorting the completed packets a second time.
        const auto EmitStart = bCapturePerformance
            ? FPerformanceClock::now() : FPerformanceClock::time_point{};
        DrawList.Emit(*ActivePass, EmitState);
        const auto EmitEnd = bCapturePerformance
            ? FPerformanceClock::now() : FPerformanceClock::time_point{};
        const bool bRenderPassEnded = PassContext.EndRenderPass();
        const auto PassEnd = bCapturePerformance
            ? FPerformanceClock::now() : FPerformanceClock::time_point{};

        if (bCapturePerformance)
        {
            uint32_t ValidPacketCount = 0;
            uint32_t InstancedPacketCount = 0;
            uint64_t InstanceTotal = 0;
            for (int32_t PacketIndex = 0; PacketIndex < DrawList.Num(); ++PacketIndex)
            {
                const FDrawPacket& Packet = DrawList.GetPacket(PacketIndex);
                if (!Packet.GetProgram())
                    continue;
                ++ValidPacketCount;
                InstanceTotal += Packet.InstanceCount;
                if (Packet.InstanceCount > 1)
                    ++InstancedPacketCount;
            }

            const auto ToMilliseconds = [](const FPerformanceClock::time_point& Start,
                                            const FPerformanceClock::time_point& End)
            {
                return std::chrono::duration<double, std::milli>(End - Start).count();
            };
            FDashboardRendererTelemetry Metrics;
            Metrics.Sample = PerformanceDiagnosticFrame;
            Metrics.ScenePrimitives = static_cast<uint32_t>(ViewFamily.Scene->GetPrimitiveCount());
            Metrics.VisiblePrimitives = static_cast<uint32_t>(VisiblePrimitives.Num());
            Metrics.ResolvedPrograms = ResolvedProgramCount;
            Metrics.ReorderablePrimitives = static_cast<uint32_t>(ReorderablePrimitiveCount);
            Metrics.OrderedPrimitives = static_cast<uint32_t>(OrderedPrimitiveIndices.Num());
            Metrics.DrawPackets = static_cast<uint32_t>(DrawList.Num());
            Metrics.ValidDrawPackets = ValidPacketCount;
            Metrics.InstancedPackets = InstancedPacketCount;
            Metrics.DrawInstances = InstanceTotal;
            Metrics.ProgramCacheEntries = static_cast<uint32_t>(CachedPrograms.Num());
            Metrics.GatherMilliseconds = ToMilliseconds(GatherStart, GatherEnd);
            Metrics.ResolveMilliseconds = ToMilliseconds(ProgramResolveStart, ProgramResolveEnd);
            Metrics.SortMilliseconds = ToMilliseconds(ProgramResolveEnd, SortEnd);
            Metrics.PassSetupMilliseconds = ToMilliseconds(PassSetupStart, PassSetupEnd);
            Metrics.PacketBuildMilliseconds = ToMilliseconds(PacketBuildStart, PacketBuildEnd);
            Metrics.EmitMilliseconds = ToMilliseconds(EmitStart, EmitEnd);
            Metrics.PassEndMilliseconds = ToMilliseconds(EmitEnd, PassEnd);
            Metrics.TotalMilliseconds = ToMilliseconds(FrameStart, PassEnd);
            FConsoleDashboard::Get().PublishRendererTelemetry(Metrics);
        }

        // Clear borrowed views after synchronous emission and before scene mutation can occur.
        DrawList.Clear();
        if (!bRenderPassEnded)
            return false;
        bRenderedAnyView = true;
    }

    return bRenderedAnyView;
}
