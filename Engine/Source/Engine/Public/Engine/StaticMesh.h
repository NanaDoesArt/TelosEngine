#pragma once

#include "EngineAPI.h"
#include "Assets/Asset.h"
#include "Object/Object.h"
#include "RenderCore/GPUResources.h"
#include "Templates/SmartPointer.h"

#include "StaticMesh.generated.h"

#include <cstdint>

// Engine-side static mesh asset. It owns the geometry GPU buffers shared by
// components that reference it (the equivalent of UStaticMesh's render data)
// and carries no per-component or scene state.
// StaticMesh is a reflected RObject so it participates in the object runtime,
// and it is an RAsset (addressable content base) so it can be registered,
// serialized and looked up as an asset.
RCLASS()
class Engine_API RStaticMesh : public RAsset
{
    GENERATED()

public:
    RStaticMesh() = default;
    ~RStaticMesh() override;

    RStaticMesh(const RStaticMesh&) = delete;
    RStaticMesh& operator=(const RStaticMesh&) = delete;

    // Creates the vertex buffer from a contiguous array of InVertexCount
    // vertices matching Layout.Stride.
    bool CreateVertexBuffer(
        FRenderDevice& Device,
        const FRenderVertexLayout& Layout,
        const void* Vertices,
        uint32_t InVertexCount,
        const char* DebugName = nullptr);
    bool CreateVertexBuffer(
        FRenderDevice& Device,
        const FRenderVertexBufferDesc& Desc,
        const void* InitialData,
        uint32_t InVertexCount);

    // Creates the index buffer from a contiguous array of InIndexCount indices.
    bool CreateIndexBuffer(
        FRenderDevice& Device,
        const void* Indices,
        uint32_t InIndexCount,
        bool b32BitIndices = true,
        const char* DebugName = nullptr);
    bool CreateIndexBuffer(
        FRenderDevice& Device,
        const FRenderIndexBufferDesc& Desc,
        const void* InitialData,
        uint32_t InIndexCount);

    void ReleaseResources();
    bool IsValid() const;
    bool HasVertexBuffer() const { return VertexBuffer.IsValid() && VertexBuffer->IsValid(); }
    bool HasIndexBuffer() const { return IndexBuffer.IsValid() && IndexBuffer->IsValid(); }

    TSharedPtr<FVertexBuffer> GetVertexBufferOwner() const { return VertexBuffer; }
    FVertexBuffer* GetVertexBuffer() const { return VertexBuffer.Get(); }
    TSharedPtr<FIndexBuffer> GetIndexBufferOwner() const { return IndexBuffer; }
    FIndexBuffer* GetIndexBuffer() const { return IndexBuffer.Get(); }

    uint32_t GetVertexCount() const { return VertexCount; }
    uint32_t GetIndexCount() const { return IndexCount; }

    void SetBounds(const FVector3f& Center, float Radius);
    const FVector3f& GetBoundsCenter() const { return BoundsCenter; }
    float GetBoundsRadius() const { return BoundsRadius; }
    bool HasBounds() const { return bHasBounds; }

private:
    TSharedPtr<FVertexBuffer> VertexBuffer;
    TSharedPtr<FIndexBuffer> IndexBuffer;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    FVector3f BoundsCenter = FVector3f::ZeroVector;
    float BoundsRadius = 0.0f;
    bool bHasBounds = false;
};
