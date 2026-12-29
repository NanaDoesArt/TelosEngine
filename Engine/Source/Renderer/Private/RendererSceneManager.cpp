#include "Renderer/RendererSceneManager.h"

#include "Async/ThreadContext.h"
#include "RHI/Primitives.h"

#include <limits>

bool FRendererSceneManager::Initialize(FRenderDevice& InDevice)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::Initialize");
    if (!InDevice.IsInitialized())
        return false;

    Device = &InDevice;
    return true;
}

void FRendererSceneManager::Shutdown()
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::Shutdown");
    if (Device && Device->IsInitialized())
        Device->WaitIdle();

    RetiredPrimitives.Empty();
    Scenes.Empty();
    SceneIndices.Empty();
    Device = nullptr;
}

void FRendererSceneManager::RetirePrimitive(const FScenePrimitive& Primitive)
{
    if (!Device || !Device->IsInitialized())
        return;

    IRHIFence* Fence = Device->GetGraphicsRetirementFence();
    if (!Fence)
    {
        // With no timeline fence, CollectRetiredResources performs the rare
        // device-idle fallback before releasing these shared resource handles.
        FRetiredPrimitive& Retired = RetiredPrimitives.Emplace();
        Retired.Primitive = Primitive;
        Retired.GraphicsFenceValue = std::numeric_limits<uint64_t>::max();
        return;
    }

    const uint64_t FenceValue = Device->GetLastGraphicsRetirementValue();
    if (FenceValue == 0 || Fence->GetCompletedValue() >= FenceValue)
        return;

    FRetiredPrimitive& Retired = RetiredPrimitives.Emplace();
    Retired.Primitive = Primitive;
    Retired.GraphicsFenceValue = FenceValue;
}

void FRendererSceneManager::CollectRetiredResources()
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::CollectRetiredResources");
    if (RetiredPrimitives.IsEmpty())
        return;

    if (!Device || !Device->IsInitialized())
    {
        RetiredPrimitives.Empty();
        return;
    }

    IRHIFence* Fence = Device->GetGraphicsRetirementFence();
    if (!Fence)
    {
        // Timeline creation failure is unusual; preserve correctness with a rare
        // teardown-style wait rather than releasing resources still in use.
        Device->WaitIdle();
        RetiredPrimitives.Empty();
        return;
    }

    const uint64_t CompletedValue = Fence->GetCompletedValue();
    for (int32_t Index = RetiredPrimitives.Num() - 1; Index >= 0; --Index)
    {
        if (RetiredPrimitives[Index].GraphicsFenceValue <= CompletedValue)
            RetiredPrimitives.RemoveAt(Index);
    }
}

FRendererSceneManager::FSceneEntry* FRendererSceneManager::FindEntry(uint64_t SceneId)
{
    const int32_t* Index = SceneIndices.Find(SceneId);
    return Index && Scenes.IsValidIndex(*Index) ? &Scenes[*Index] : nullptr;
}

const FRendererSceneManager::FSceneEntry* FRendererSceneManager::FindEntry(uint64_t SceneId) const
{
    const int32_t* Index = SceneIndices.Find(SceneId);
    return Index && Scenes.IsValidIndex(*Index) ? &Scenes[*Index] : nullptr;
}

bool FRendererSceneManager::CreateScene(uint64_t SceneId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::CreateScene");
    if (!Device || !Device->IsInitialized() || SceneId == 0 || SceneIndices.Contains(SceneId))
        return false;

    const int32_t SceneIndex = Scenes.Num();
    FSceneEntry& Entry = Scenes.Emplace();
    Entry.SceneId = SceneId;
    Entry.Scene = MakeUnique<FScene>();
    if (!Entry.Scene.IsValid())
    {
        Scenes.RemoveAt(SceneIndex);
        return false;
    }

    SceneIndices.Add(SceneId, SceneIndex);
    return true;
}

bool FRendererSceneManager::DestroyScene(uint64_t SceneId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::DestroyScene");
    const int32_t* FoundIndex = SceneIndices.Find(SceneId);
    if (!FoundIndex || !Scenes.IsValidIndex(*FoundIndex))
        return false;

    const int32_t Index = *FoundIndex;
    FSceneEntry& Entry = Scenes[Index];
    if (Entry.Scene.IsValid())
    {
        for (uint32_t PrimitiveIndex = 0;
            PrimitiveIndex < Entry.Scene->GetPrimitiveCount(); ++PrimitiveIndex)
        {
            if (const FScenePrimitive* Primitive = Entry.Scene->GetPrimitiveAt(PrimitiveIndex))
                RetirePrimitive(*Primitive);
        }
    }

    SceneIndices.Remove(SceneId);
    const int32_t LastIndex = Scenes.Num() - 1;
    if (Index != LastIndex)
    {
        Scenes[Index] = eastl::move(Scenes[LastIndex]);
        SceneIndices.Add(Scenes[Index].SceneId, Index);
    }
    Scenes.RemoveAt(LastIndex);
    return true;
}

bool FRendererSceneManager::RegisterPrimitive(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FScenePrimitive& Primitive)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::RegisterPrimitive");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid() || ComponentId == 0)
        return false;

    if (Entry->PrimitiveIdsByComponent.Contains(ComponentId))
        return UpdatePrimitive(SceneId, ComponentId, Primitive);

    const uint64_t PrimitiveId = Entry->Scene->AddPrimitive(Primitive);
    if (PrimitiveId == 0)
        return false;

    Entry->PrimitiveIdsByComponent.Add(ComponentId, PrimitiveId);
    return true;
}

bool FRendererSceneManager::UpdatePrimitive(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FScenePrimitive& Primitive)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::UpdatePrimitive");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid())
        return false;

    const uint64_t* PrimitiveId = Entry->PrimitiveIdsByComponent.Find(ComponentId);
    if (!PrimitiveId)
        return RegisterPrimitive(SceneId, ComponentId, Primitive);

    const FScenePrimitive* Existing = Entry->Scene->FindPrimitive(*PrimitiveId);
    if (!Existing)
        return false;

    const bool bResourceBindingsChanged = !Existing->HasSameResourceBindings(Primitive);
    if (bResourceBindingsChanged)
        RetirePrimitive(*Existing);

    return Entry->Scene->UpdatePrimitive(*PrimitiveId, Primitive);
}

bool FRendererSceneManager::UpdatePrimitiveTransform(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FTransform3f& WorldTransform,
    const FVector3f& LocalBoundsCenter,
    float LocalBoundsRadius,
    bool bHasBounds)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::UpdatePrimitiveTransform");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid())
        return false;

    const uint64_t* PrimitiveId = Entry->PrimitiveIdsByComponent.Find(ComponentId);
    if (!PrimitiveId)
        return false;

    return Entry->Scene->UpdatePrimitiveTransform(
        *PrimitiveId, WorldTransform, LocalBoundsCenter, LocalBoundsRadius, bHasBounds);
}

bool FRendererSceneManager::UnregisterPrimitive(uint64_t SceneId, uint64_t ComponentId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::UnregisterPrimitive");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid())
        return false;

    const uint64_t* PrimitiveId = Entry->PrimitiveIdsByComponent.Find(ComponentId);
    if (!PrimitiveId)
        return false;

    const uint64_t StablePrimitiveId = *PrimitiveId;
    if (const FScenePrimitive* Existing = Entry->Scene->FindPrimitive(StablePrimitiveId))
        RetirePrimitive(*Existing);
    if (!Entry->Scene->RemovePrimitive(StablePrimitiveId))
        return false;

    Entry->PrimitiveIdsByComponent.Remove(ComponentId);
    return true;
}

bool FRendererSceneManager::RegisterLight(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FSceneLight& Light)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::RegisterLight");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid() || ComponentId == 0)
        return false;

    if (Entry->LightIdsByComponent.Contains(ComponentId))
        return UpdateLight(SceneId, ComponentId, Light);

    const uint64_t LightId = Entry->Scene->AddLight(Light);
    if (LightId == 0)
        return false;

    Entry->LightIdsByComponent.Add(ComponentId, LightId);
    return true;
}

bool FRendererSceneManager::UpdateLight(
    uint64_t SceneId,
    uint64_t ComponentId,
    const FSceneLight& Light)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::UpdateLight");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid())
        return false;

    const uint64_t* LightId = Entry->LightIdsByComponent.Find(ComponentId);
    if (!LightId)
        return RegisterLight(SceneId, ComponentId, Light);

    return Entry->Scene->UpdateLight(*LightId, Light);
}

bool FRendererSceneManager::UnregisterLight(uint64_t SceneId, uint64_t ComponentId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::UnregisterLight");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid())
        return false;

    const uint64_t* LightId = Entry->LightIdsByComponent.Find(ComponentId);
    if (!LightId)
        return false;

    const uint64_t StableLightId = *LightId;
    if (!Entry->Scene->RemoveLight(StableLightId))
        return false;

    Entry->LightIdsByComponent.Remove(ComponentId);
    return true;
}

FScene* FRendererSceneManager::FindScene(uint64_t SceneId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::FindScene");
    FSceneEntry* Entry = FindEntry(SceneId);
    return Entry && Entry->Scene.IsValid() ? Entry->Scene.Get() : nullptr;
}

const FScene* FRendererSceneManager::FindScene(uint64_t SceneId) const
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::FindScene");
    const FSceneEntry* Entry = FindEntry(SceneId);
    return Entry && Entry->Scene.IsValid() ? Entry->Scene.Get() : nullptr;
}
