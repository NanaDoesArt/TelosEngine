#include "Renderer/RendererSceneManager.h"

#include "Async/ThreadContext.h"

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
    if (SceneId == 0 || FindEntry(SceneId))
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

        return Entry->Scene->UpdatePrimitive(Entry->PrimitiveIds[Index], Primitive);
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

        Entry->Scene->RemovePrimitive(Entry->PrimitiveIds[Index]);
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
