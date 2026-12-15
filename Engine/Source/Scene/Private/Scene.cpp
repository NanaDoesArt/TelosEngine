#include "Scene/Scene.h"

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

#include "Core.h"

class FSceneModule : public IModuleInterface
{
public:
    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Scene] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Info, "[Engine_Scene] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FSceneModule)
