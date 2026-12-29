#pragma once

#include "EngineAPI.h"
#include "Assets/Asset.h"
#include "Object/Object.h"
#include "RenderCore/GPUResources.h"
#include "Templates/SmartPointer.h"

#include "StaticMesh.generated.h"

#include <cstdint>

// Addressable static geometry asset. CPU vertex/index data is the serialized
// source of truth; the RenderCore buffers are rebuilt for the active device.
RCLASS()
class Engine_API RStaticMesh : public RAsset
{
    GENERATED()

public:
    RStaticMesh() = default;
    ~RStaticMesh() override;

    RStaticMesh(const RStaticMesh&) = delete;
    RStaticMesh& operator=(const RStaticMesh&) = delete;

    bool SetVertexData(
        const FRenderVertexLayout& Layout,
        const void* Vertices,
        uint32_t InVertexCount,
        const char* DebugName = nullptr);
    bool SetIndexData(
        const void* Indices,
        uint32_t InIndexCount,
        bool b32BitIndices = true,
        const char* DebugName = nullptr);
    void ClearIndexData();

    // Compatibility helpers for tools that already have a render device.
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

    bool InitializeResources(FRenderDevice& Device);
    void ReleaseResources();

    bool HasSourceGeometry() const;
    bool IsValid() const;
    bool HasVertexBuffer() const { return VertexBuffer.IsValid() && VertexBuffer->IsValid(); }
    bool HasIndexBuffer() const { return IndexBuffer.IsValid() && IndexBuffer->IsValid(); }

    TSharedPtr<FVertexBuffer> GetVertexBufferOwner() const { return VertexBuffer; }
    FVertexBuffer* GetVertexBuffer() const { return VertexBuffer.Get(); }
    TSharedPtr<FIndexBuffer> GetIndexBufferOwner() const { return IndexBuffer; }
    FIndexBuffer* GetIndexBuffer() const { return IndexBuffer.Get(); }
    TSharedPtr<FStorageBuffer> GetIndirectArgumentsOwner() const { return IndirectArguments; }
    TSharedPtr<FStorageBuffer> GetTileBoundsOwner() const { return TileBounds; }
    TSharedPtr<FStorageBuffer> GetTileCommandSourceOwner() const { return TileCommandSource; }
    TSharedPtr<FShaderProgram> GetTileVisibilityProgram() const { return TileVisibilityProgram; }
    bool UsesIndirectDraws() const { return IndirectDrawCount != 0 && IndirectArguments.IsValid(); }
    uint32_t GetIndirectDrawCount() const { return IndirectDrawCount; }
    void SetTileVisibilityProgram(const TSharedPtr<FShaderProgram>& Program);

    uint32_t GetVertexCount() const { return VertexCount; }
    uint32_t GetRenderVertexCount() const
    {
        return HasVertexBuffer()
            ? VertexBuffer->GetDesc().Size / VertexBuffer->GetDesc().Layout.Stride
            : VertexCount;
    }
    uint32_t GetIndexCount() const { return IndexCount; }
    const FRenderVertexLayout& GetVertexLayout() const { return VertexLayout; }
    const TArray<uint8_t>& GetVertexData() const { return VertexData; }
    const TArray<uint8_t>& GetIndexData() const { return IndexData; }
    bool Uses32BitIndices() const { return b32BitIndices; }

    void SetBounds(const FVector3f& Center, float Radius);
    const FVector3f& GetBoundsCenter() const { return BoundsCenter; }
    float GetBoundsRadius() const { return BoundsRadius; }
    bool HasBounds() const { return bHasBounds; }

    void Serialize(FArchive& Ar) override;

private:
    bool ValidateSourceGeometry() const;

    FRenderVertexLayout VertexLayout;
    TArray<uint8_t> VertexData;
    TArray<uint8_t> IndexData;
    FString VertexDebugName;
    FString IndexDebugName;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    bool b32BitIndices = true;

    TSharedPtr<FVertexBuffer> VertexBuffer;
    TSharedPtr<FIndexBuffer> IndexBuffer;
    TSharedPtr<FStorageBuffer> IndirectArguments;
    TSharedPtr<FStorageBuffer> TileBounds;
    TSharedPtr<FStorageBuffer> TileCommandSource;
    TSharedPtr<FShaderProgram> TileVisibilityProgram;
    uint32_t IndirectDrawCount = 0;
    uint32_t RuntimeVertexCount = 0;

    FVector3f BoundsCenter = FVector3f::ZeroVector;
    float BoundsRadius = 0.0f;
    bool bHasBounds = false;
};
