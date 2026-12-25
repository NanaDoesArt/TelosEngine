#pragma once

#include "RendererAPI.h"
#include "Renderer/Scene.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/SmartPointer.h"
#include "RenderCore/RenderDevice.h"

#include <cstdint>

// Renderer-owned registry of render scenes. World/gameplay objects identify a scene
// by a stable ID, but never own or directly access its FScene storage.
class Renderer_API FRendererSceneManager
{
public:
    FRendererSceneManager() = default;
    ~FRendererSceneManager() = default;

    FRendererSceneManager(const FRendererSceneManager&) = delete;
    FRendererSceneManager& operator=(const FRendererSceneManager&) = delete;

    bool Initialize(FRenderDevice& Device);
    void Shutdown();
    void CollectRetiredResources();

    bool CreateScene(uint64_t SceneId);
    bool DestroyScene(uint64_t SceneId);

    bool RegisterPrimitive(
        uint64_t SceneId,
        uint64_t ComponentId,
        const FScenePrimitive& Primitive);
    bool UpdatePrimitive(
        uint64_t SceneId,
        uint64_t ComponentId,
        const FScenePrimitive& Primitive);
    bool UpdatePrimitiveTransform(
        uint64_t SceneId,
        uint64_t ComponentId,
        const FTransform3f& WorldTransform,
        const FVector3f& LocalBoundsCenter,
        float LocalBoundsRadius,
        bool bHasBounds);
    bool UnregisterPrimitive(uint64_t SceneId, uint64_t ComponentId);

    bool RegisterLight(uint64_t SceneId, uint64_t ComponentId, const FSceneLight& Light);
    bool UpdateLight(uint64_t SceneId, uint64_t ComponentId, const FSceneLight& Light);
    bool UnregisterLight(uint64_t SceneId, uint64_t ComponentId);

    FScene* FindScene(uint64_t SceneId);
    const FScene* FindScene(uint64_t SceneId) const;

private:
    struct FSceneEntry
    {
        uint64_t SceneId = 0;
        TUniquePtr<FScene> Scene;
        TMap<uint64_t, uint64_t> PrimitiveIdsByComponent;
        TMap<uint64_t, uint64_t> LightIdsByComponent;
    };

    struct FRetiredPrimitive
    {
        FScenePrimitive Primitive;
        uint64_t GraphicsFenceValue = 0;
    };

    FSceneEntry* FindEntry(uint64_t SceneId);
    const FSceneEntry* FindEntry(uint64_t SceneId) const;
    void RetirePrimitive(const FScenePrimitive& Primitive);

    TArray<FSceneEntry> Scenes;
    TMap<uint64_t, int32_t> SceneIndices;
    TArray<FRetiredPrimitive> RetiredPrimitives;
    FRenderDevice* Device = nullptr;
};
