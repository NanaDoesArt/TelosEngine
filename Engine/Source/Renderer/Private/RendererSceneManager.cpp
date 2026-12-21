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
    for (FSceneEntry& Entry : Scenes)
        if (Entry.SceneId == SceneId)
            return &Entry;
    return nullptr;
}

const FRendererSceneManager::FSceneEntry* FRendererSceneManager::FindEntry(uint64_t SceneId) const
{
    for (const FSceneEntry& Entry : Scenes)
        if (Entry.SceneId == SceneId)
            return &Entry;
    return nullptr;
}

bool FRendererSceneManager::CreateScene(uint64_t SceneId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::CreateScene");
    if (!Device || !Device->IsInitialized() || SceneId == 0 || FindEntry(SceneId))
        return false;

    FSceneEntry& Entry = Scenes.Emplace();
    Entry.SceneId = SceneId;
    Entry.Scene = MakeUnique<FScene>();
    return Entry.Scene.IsValid();
}

bool FRendererSceneManager::DestroyScene(uint64_t SceneId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::DestroyScene");
    for (int32_t Index = 0; Index < Scenes.Num(); ++Index)
    {
        if (Scenes[Index].SceneId != SceneId)
            continue;

        FSceneEntry& Entry = Scenes[Index];
        if (Entry.Scene.IsValid())
            for (uint64_t PrimitiveId : Entry.PrimitiveIds)
                if (const FScenePrimitive* Primitive = Entry.Scene->FindPrimitive(PrimitiveId))
                    RetirePrimitive(*Primitive);

        Scenes.RemoveAt(Index);
        return true;
    }
    return false;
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

    for (int32_t Index = 0; Index < Entry->ComponentIds.Num(); ++Index)
    {
        if (Entry->ComponentIds[Index] == ComponentId)
            return UpdatePrimitive(SceneId, ComponentId, Primitive);
    }

    const uint64_t PrimitiveId = Entry->Scene->AddPrimitive(Primitive);
    if (PrimitiveId == 0)
        return false;

    Entry->ComponentIds.Add(ComponentId);
    Entry->PrimitiveIds.Add(PrimitiveId);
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

    for (int32_t Index = 0; Index < Entry->ComponentIds.Num(); ++Index)
    {
        if (Entry->ComponentIds[Index] != ComponentId)
            continue;

        const uint64_t PrimitiveId = Entry->PrimitiveIds[Index];
        const FScenePrimitive* Existing = Entry->Scene->FindPrimitive(PrimitiveId);
        if (!Existing)
            return false;

        const bool bResourceBindingsChanged =
            Existing->VertexBuffer.Get() != Primitive.VertexBuffer.Get()
            || Existing->IndexBuffer.Get() != Primitive.IndexBuffer.Get()
            || Existing->Program.Get() != Primitive.Program.Get()
            || Existing->BaseColorTexture.Get() != Primitive.BaseColorTexture.Get();
        if (bResourceBindingsChanged)
            RetirePrimitive(*Existing);

        return Entry->Scene->UpdatePrimitive(PrimitiveId, Primitive);
    }

    return RegisterPrimitive(SceneId, ComponentId, Primitive);
}

bool FRendererSceneManager::UnregisterPrimitive(uint64_t SceneId, uint64_t ComponentId)
{
    FThreadContext::CheckRenderThread("FRendererSceneManager::UnregisterPrimitive");
    FSceneEntry* Entry = FindEntry(SceneId);
    if (!Entry || !Entry->Scene.IsValid())
        return false;

    for (int32_t Index = Entry->ComponentIds.Num() - 1; Index >= 0; --Index)
    {
        if (Entry->ComponentIds[Index] != ComponentId)
            continue;

        const uint64_t PrimitiveId = Entry->PrimitiveIds[Index];
        if (const FScenePrimitive* Existing = Entry->Scene->FindPrimitive(PrimitiveId))
            RetirePrimitive(*Existing);
        Entry->Scene->RemovePrimitive(PrimitiveId);
        Entry->ComponentIds.RemoveAt(Index);
        Entry->PrimitiveIds.RemoveAt(Index);
        return true;
    }
    return false;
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
