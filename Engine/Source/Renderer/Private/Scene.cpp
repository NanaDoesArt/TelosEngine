#include "Renderer/Scene.h"

uint64_t FScene::AddPrimitive(const FScenePrimitive& InPrimitive)
{
    FScenePrimitive Primitive = InPrimitive;
    Primitive.Id = NextPrimitiveId++;
    if (NextPrimitiveId == 0)
        NextPrimitiveId = 1;
    Primitives.Add(Primitive);
    return Primitive.Id;
}

bool FScene::UpdatePrimitive(uint64_t PrimitiveId, const FScenePrimitive& InPrimitive)
{
    for (FScenePrimitive& Primitive : Primitives)
    {
        if (Primitive.Id == PrimitiveId)
        {
            const uint64_t StableId = Primitive.Id;
            Primitive = InPrimitive;
            Primitive.Id = StableId;
            return true;
        }
    }
    return false;
}


FScenePrimitive* FScene::FindPrimitive(uint64_t PrimitiveId)
{
    for (FScenePrimitive& Primitive : Primitives)
        if (Primitive.Id == PrimitiveId)
            return &Primitive;
    return nullptr;
}

const FScenePrimitive* FScene::FindPrimitive(uint64_t PrimitiveId) const
{
    for (const FScenePrimitive& Primitive : Primitives)
        if (Primitive.Id == PrimitiveId)
            return &Primitive;
    return nullptr;
}

bool FScene::RemovePrimitive(uint64_t PrimitiveId)
{
    for (int32_t Index = 0; Index < Primitives.Num(); ++Index)
    {
        if (Primitives[Index].Id == PrimitiveId)
        {
            Primitives.RemoveAt(Index);
            return true;
        }
    }
    return false;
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

