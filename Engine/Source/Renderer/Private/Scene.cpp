#include "Renderer/Scene.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cmath>

namespace
{
    std::atomic<uint64_t> NextSceneInstanceId{1};

    constexpr uint64_t SceneSortHashOffset = 1469598103934665603ull;
    constexpr uint64_t SceneSortHashPrime = 1099511628211ull;

    void MixSortValue(uint64_t& Hash, uint64_t Value)
    {
        Hash ^= Value;
        Hash *= SceneSortHashPrime;
    }

    void MixSortString(uint64_t& Hash, const char* Value)
    {
        if (!Value)
        {
            MixSortValue(Hash, 0);
            return;
        }

        while (*Value)
            MixSortValue(Hash, static_cast<uint8_t>(*Value++));
        MixSortValue(Hash, 0xffu);
    }

    void MixSortFloat(uint64_t& Hash, float Value)
    {
        // Numeric equality treats +0 and -0 as the same pipeline state.
        uint32_t Bits = 0;
        if (Value != 0.0f)
            std::memcpy(&Bits, &Value, sizeof(Bits));
        MixSortValue(Hash, Bits);
    }

    FSceneLight SanitizeSceneLight(const FSceneLight& InLight, uint64_t StableId)
    {
        FSceneLight Light = InLight;
        Light.Id = StableId;

        const auto FiniteOrZero = [](float Value)
        {
            return std::isfinite(Value) ? Value : 0.0f;
        };
        Light.Position = FVector3f(
            FiniteOrZero(Light.Position.X),
            FiniteOrZero(Light.Position.Y),
            FiniteOrZero(Light.Position.Z));
        Light.Direction = FVector3f(
            FiniteOrZero(Light.Direction.X),
            FiniteOrZero(Light.Direction.Y),
            FiniteOrZero(Light.Direction.Z)).GetSafeNormal();
        if (Light.Direction.LengthSquared() <= 1.0e-6f)
            Light.Direction = FVector3f(-1.0f, 0.0f, -0.25f).GetSafeNormal();

        Light.Color = FVector3f(
            std::max(0.0f, FiniteOrZero(Light.Color.X)),
            std::max(0.0f, FiniteOrZero(Light.Color.Y)),
            std::max(0.0f, FiniteOrZero(Light.Color.Z)));
        Light.Intensity = std::max(0.0f, FiniteOrZero(Light.Intensity));
        Light.Radius = std::max(0.001f, FiniteOrZero(Light.Radius));
        return Light;
    }

    void MixSortUniform(uint64_t& Hash, const FShaderUniform& Uniform)
    {
        MixSortValue(Hash, Uniform.IsValid() ? 1u : 0u);
        if (!Uniform.IsValid())
            return;

        MixSortString(Hash, Uniform.GetDesc().Name.CStr());
        MixSortValue(Hash, Uniform.GetDesc().Count);
    }

    void MixSortStencilFace(uint64_t& Hash, const FRenderStencilFaceState& Face)
    {
        MixSortValue(Hash, static_cast<uint64_t>(Face.Compare));
        MixSortValue(Hash, static_cast<uint64_t>(Face.StencilFail));
        MixSortValue(Hash, static_cast<uint64_t>(Face.DepthFail));
        MixSortValue(Hash, static_cast<uint64_t>(Face.Pass));
    }

    void RefreshScenePrimitiveDerivedData(FScenePrimitive& Primitive)
    {
        Primitive.CachedWorldMatrix = Primitive.Transform.ToMatrix();

        uint64_t Hash = SceneSortHashOffset;
        MixSortValue(Hash, reinterpret_cast<std::uintptr_t>(Primitive.Program.Get()));
        MixSortValue(Hash, Primitive.Material.IsValid()
            ? Primitive.Material->GetBatchingHash() : 0);

        const FRenderPipelineState& State = Primitive.PipelineState;
        MixSortValue(Hash, static_cast<uint64_t>(State.CullMode));
        MixSortValue(Hash, static_cast<uint64_t>(State.DepthCompare));
        MixSortValue(Hash, State.bDepthTest);
        MixSortValue(Hash, State.bDepthWrite);
        MixSortValue(Hash, State.bBlendEnabled);
        MixSortValue(Hash, static_cast<uint64_t>(State.FrontFace));
        MixSortValue(Hash, static_cast<uint64_t>(State.PolygonMode));
        MixSortValue(Hash, State.bDepthClampEnabled);
        MixSortValue(Hash, State.bDepthBiasEnabled);
        MixSortFloat(Hash, State.DepthBiasConstant);
        MixSortFloat(Hash, State.DepthBiasSlope);
        MixSortFloat(Hash, State.DepthBiasClamp);
        MixSortValue(Hash, State.bStencilTest);
        MixSortValue(Hash, State.StencilReadMask);
        MixSortValue(Hash, State.StencilWriteMask);
        MixSortStencilFace(Hash, State.FrontStencil);
        MixSortStencilFace(Hash, State.BackStencil);
        MixSortValue(Hash, State.bAlphaToCoverage);
        MixSortValue(Hash, State.SampleCount);
        MixSortValue(Hash, static_cast<uint64_t>(State.ColorBlendStates.Num()));
        for (const FRenderBlendAttachmentState& Blend : State.ColorBlendStates)
        {
            MixSortValue(Hash, Blend.bEnabled);
            MixSortValue(Hash, static_cast<uint64_t>(Blend.SourceColor));
            MixSortValue(Hash, static_cast<uint64_t>(Blend.DestinationColor));
            MixSortValue(Hash, static_cast<uint64_t>(Blend.ColorOperation));
            MixSortValue(Hash, static_cast<uint64_t>(Blend.SourceAlpha));
            MixSortValue(Hash, static_cast<uint64_t>(Blend.DestinationAlpha));
            MixSortValue(Hash, static_cast<uint64_t>(Blend.AlphaOperation));
            MixSortValue(Hash, static_cast<uint64_t>(Blend.WriteMask));
        }

        MixSortValue(Hash, reinterpret_cast<std::uintptr_t>(Primitive.VertexBuffer.Get()));
        MixSortValue(Hash, reinterpret_cast<std::uintptr_t>(Primitive.IndexBuffer.Get()));
        MixSortValue(Hash, Primitive.IndexCount);
        MixSortValue(Hash, Primitive.FirstIndex);
        MixSortValue(Hash, Primitive.VertexCount);
        MixSortValue(Hash, Primitive.FirstVertex);
        MixSortUniform(Hash, Primitive.ViewProjectionUniformOverride);
        MixSortValue(Hash, static_cast<uint64_t>(Primitive.TextureBindings.Num()));
        for (const FDrawTextureBinding& Binding : Primitive.TextureBindings)
        {
            MixSortValue(Hash, Binding.Stage);
            MixSortUniform(Hash, Binding.SamplerUniform);
            MixSortValue(Hash, reinterpret_cast<std::uintptr_t>(Binding.Texture.Get()));
        }

        Primitive.SortKey = Hash;
    }
}

FScene::FScene()
{
    InstanceId = NextSceneInstanceId.fetch_add(1, std::memory_order_relaxed);
    if (InstanceId == 0)
        InstanceId = NextSceneInstanceId.fetch_add(1, std::memory_order_relaxed);
}

void FScene::AdvanceRevision()
{
    ++Revision;
    if (Revision == 0)
        ++Revision;
}

uint64_t FScene::AddPrimitive(const FScenePrimitive& InPrimitive)
{
    FScenePrimitive Primitive = InPrimitive;
    Primitive.Id = NextPrimitiveId++;
    if (NextPrimitiveId == 0)
        NextPrimitiveId = 1;
    RefreshScenePrimitiveDerivedData(Primitive);
    const int32_t PrimitiveIndex = Primitives.Num();
    Primitives.Add(Primitive);
    PrimitiveIndices.Add(Primitive.Id, PrimitiveIndex);
    AdvanceRevision();
    return Primitive.Id;
}

bool FScene::UpdatePrimitive(uint64_t PrimitiveId, const FScenePrimitive& InPrimitive)
{
    const int32_t* PrimitiveIndex = PrimitiveIndices.Find(PrimitiveId);
    if (!PrimitiveIndex || !Primitives.IsValidIndex(*PrimitiveIndex))
        return false;
    FScenePrimitive& Primitive = Primitives[*PrimitiveIndex];
    const uint64_t StableId = Primitive.Id;
    Primitive = InPrimitive;
    Primitive.Id = StableId;
    RefreshScenePrimitiveDerivedData(Primitive);
    AdvanceRevision();
    return true;
}


const FScenePrimitive* FScene::FindPrimitive(uint64_t PrimitiveId) const
{
    const int32_t* PrimitiveIndex = PrimitiveIndices.Find(PrimitiveId);
    return PrimitiveIndex && Primitives.IsValidIndex(*PrimitiveIndex)
        ? &Primitives[*PrimitiveIndex] : nullptr;
}

bool FScene::UpdatePrimitiveTransform(
    uint64_t PrimitiveId,
    const FTransform3f& WorldTransform,
    const FVector3f& LocalBoundsCenter,
    float LocalBoundsRadius,
    bool bHasBounds)
{
    const int32_t* PrimitiveIndex = PrimitiveIndices.Find(PrimitiveId);
    if (!PrimitiveIndex || !Primitives.IsValidIndex(*PrimitiveIndex))
        return false;

    FScenePrimitive& Primitive = Primitives[*PrimitiveIndex];
    Primitive.Transform = WorldTransform;
    Primitive.CachedWorldMatrix = WorldTransform.ToMatrix();
    Primitive.bHasBounds = bHasBounds;
    if (bHasBounds)
    {
        const FVector3f WorldBoundsCenter =
            WorldTransform.TransformPosition(LocalBoundsCenter);
        Primitive.BoundsCenter[0] = WorldBoundsCenter.X;
        Primitive.BoundsCenter[1] = WorldBoundsCenter.Y;
        Primitive.BoundsCenter[2] = WorldBoundsCenter.Z;
        Primitive.BoundsRadius =
            LocalBoundsRadius * WorldTransform.GetMaximumAxisScale();
    }

    // Transform and bounds do not participate in SortKey. Preserve the existing
    // material/geometry key while invalidating cached view visibility/order.
    AdvanceRevision();
    return true;
}

bool FScene::RemovePrimitive(uint64_t PrimitiveId)
{
    const int32_t* FoundIndex = PrimitiveIndices.Find(PrimitiveId);
    if (!FoundIndex || !Primitives.IsValidIndex(*FoundIndex))
        return false;
    const int32_t Index = *FoundIndex;
    const int32_t LastIndex = Primitives.Num() - 1;
    if (Index != LastIndex)
    {
        Primitives[Index] = eastl::move(Primitives[LastIndex]);
        PrimitiveIndices.Add(Primitives[Index].Id, Index);
    }
    Primitives.RemoveAt(LastIndex);
    PrimitiveIndices.Remove(PrimitiveId);
    AdvanceRevision();
    return true;
}

const FScenePrimitive* FScene::GetPrimitiveAt(uint32_t Index) const
{
    return Index < static_cast<uint32_t>(Primitives.Num())
        ? &Primitives[static_cast<int32_t>(Index)]
        : nullptr;
}

uint64_t FScene::AddLight(const FSceneLight& InLight)
{
    const uint64_t LightId = NextLightId++;
    if (NextLightId == 0)
        NextLightId = 1;
    FSceneLight Light = SanitizeSceneLight(InLight, LightId);
    if (NextLightId == 0)
        NextLightId = 1;

    const int32_t Index = Lights.Num();
    Lights.Add(Light);
    LightIndices.Add(Light.Id, Index);
    AdvanceRevision();
    return Light.Id;
}

bool FScene::UpdateLight(uint64_t LightId, const FSceneLight& InLight)
{
    const int32_t* Index = LightIndices.Find(LightId);
    if (!Index || !Lights.IsValidIndex(*Index))
        return false;

    FSceneLight& Light = Lights[*Index];
    Light = SanitizeSceneLight(InLight, LightId);
    AdvanceRevision();
    return true;
}

bool FScene::RemoveLight(uint64_t LightId)
{
    const int32_t* FoundIndex = LightIndices.Find(LightId);
    if (!FoundIndex || !Lights.IsValidIndex(*FoundIndex))
        return false;

    const int32_t Index = *FoundIndex;
    const int32_t LastIndex = Lights.Num() - 1;
    if (Index != LastIndex)
    {
        Lights[Index] = eastl::move(Lights[LastIndex]);
        LightIndices.Add(Lights[Index].Id, Index);
    }
    Lights.RemoveAt(LastIndex);
    LightIndices.Remove(LightId);
    AdvanceRevision();
    return true;
}

const FSceneLight* FScene::FindLight(uint64_t LightId) const
{
    const int32_t* Index = LightIndices.Find(LightId);
    return Index && Lights.IsValidIndex(*Index) ? &Lights[*Index] : nullptr;
}

const FSceneLight* FScene::GetLightAt(uint32_t Index) const
{
    return Index < static_cast<uint32_t>(Lights.Num())
        ? &Lights[static_cast<int32_t>(Index)]
        : nullptr;
}

void FScene::GatherVisiblePrimitives(
    uint32_t ViewMask,
    TArray<const FScenePrimitive*>& OutPrimitives) const
{
    OutPrimitives.Empty();
    for (const FScenePrimitive& Primitive : Primitives)
    {
        if (Primitive.IsRenderable() && (Primitive.VisibilityMask & ViewMask) != 0)
            OutPrimitives.Add(&Primitive);
    }
}

