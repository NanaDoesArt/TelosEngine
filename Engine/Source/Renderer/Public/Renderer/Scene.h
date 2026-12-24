#pragma once

#include "RendererAPI.h"
#include "Math/Math.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "RenderCore/DrawItem.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/Texture.h"
#include "RenderCore/ShaderProgramFactory.h"

#include <cstdint>

// Scene-level primitive: a generic renderable item plus the scene/view metadata
// used for frustum visibility and scene uniform binding.
struct FScenePrimitive : FDrawItem
{
    uint64_t Id = 0;

    FShaderUniform ViewProjectionUniform;
    FShaderUniform WorldTransformUniform;

    uint32_t VisibilityMask = 0xffffffffu;

    // Derived on scene insertion/update. SortKey is an ordering accelerator only;
    // CanInstanceScenePrimitives remains the authoritative state-compatibility test.
    FMatrix4x4f CachedWorldMatrix = FMatrix4x4f::Identity();
    uint64_t SortKey = 0;
};

// Renderer-facing representation of a world's renderable state. It is owned by
// Renderer scene storage and deliberately has no RObject/gameplay dependencies.
class Renderer_API FScene
{
public:
    FScene();
    ~FScene() = default;

    FScene(const FScene&) = delete;
    FScene& operator=(const FScene&) = delete;

    uint64_t AddPrimitive(const FScenePrimitive& Primitive);
    bool UpdatePrimitive(uint64_t PrimitiveId, const FScenePrimitive& Primitive);
    bool UpdatePrimitiveTransform(
        uint64_t PrimitiveId,
        const FTransform3f& WorldTransform,
        const FVector3f& LocalBoundsCenter,
        float LocalBoundsRadius,
        bool bHasBounds);
    bool RemovePrimitive(uint64_t PrimitiveId);
    const FScenePrimitive* FindPrimitive(uint64_t PrimitiveId) const;
    void GatherVisiblePrimitives(uint32_t ViewMask, TArray<const FScenePrimitive*>& OutPrimitives) const;
    const FScenePrimitive* GetPrimitiveAt(uint32_t Index) const;
    uint32_t GetPrimitiveCount() const { return static_cast<uint32_t>(Primitives.Num()); }
    uint64_t GetInstanceId() const { return InstanceId; }
    uint64_t GetRevision() const { return Revision; }

private:
    void AdvanceRevision();

    TArray<FScenePrimitive> Primitives;
    TMap<uint64_t, int32_t> PrimitiveIndices;
    uint64_t NextPrimitiveId = 1;
    uint64_t InstanceId = 0;
    uint64_t Revision = 1;
};
