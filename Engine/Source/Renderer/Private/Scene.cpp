#include "Renderer/Scene.h"

uint64_t FScene::AddPrimitive(const FScenePrimitive& InPrimitive)
{
    FScenePrimitive Primitive = InPrimitive;
    Primitive.Id = NextPrimitiveId++;
    if (NextPrimitiveId == 0)
        NextPrimitiveId = 1;
    const int32_t PrimitiveIndex = Primitives.Num();
    Primitives.Add(Primitive);
    PrimitiveIndices.Add(Primitive.Id, PrimitiveIndex);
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
    return true;
}


FScenePrimitive* FScene::FindPrimitive(uint64_t PrimitiveId)
{
    const int32_t* PrimitiveIndex = PrimitiveIndices.Find(PrimitiveId);
    return PrimitiveIndex && Primitives.IsValidIndex(*PrimitiveIndex)
        ? &Primitives[*PrimitiveIndex] : nullptr;
}

const FScenePrimitive* FScene::FindPrimitive(uint64_t PrimitiveId) const
{
    const int32_t* PrimitiveIndex = PrimitiveIndices.Find(PrimitiveId);
    return PrimitiveIndex && Primitives.IsValidIndex(*PrimitiveIndex)
        ? &Primitives[*PrimitiveIndex] : nullptr;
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
    return true;
}

const FScenePrimitive* FScene::GetPrimitiveAt(uint32_t Index) const
{
    return Index < static_cast<uint32_t>(Primitives.Num())
        ? &Primitives[static_cast<int32_t>(Index)]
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

