#include "GameFramework/StaticMesh.h"

#include "Async/ThreadContext.h"

#include <limits>

RStaticMesh::~RStaticMesh()
{
    ReleaseResources();
}

bool RStaticMesh::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexLayout& Layout,
    const void* Vertices,
    uint32_t InVertexCount,
    const char* DebugName)
{
    if (!Layout.IsValid() || !Vertices || InVertexCount == 0)
        return false;

    const uint64_t Size = static_cast<uint64_t>(Layout.Stride) * InVertexCount;
    if (Size == 0 || Size > std::numeric_limits<uint32_t>::max())
        return false;

    FRenderVertexBufferDesc Desc;
    Desc.DebugName = DebugName ? FString(DebugName) : FString();
    Desc.Size = static_cast<uint32_t>(Size);
    Desc.Layout = Layout;
    return CreateVertexBuffer(Device, Desc, Vertices, InVertexCount);
}

bool RStaticMesh::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexBufferDesc& Desc,
    const void* InitialData,
    uint32_t InVertexCount)
{
    FThreadContext::CheckGameThread("RStaticMesh::CreateVertexBuffer");

    TSharedPtr<FVertexBuffer> Buffer = MakeShared<FVertexBuffer>();
    if (!Buffer->Create(Device, Desc, InitialData))
        return false;

    VertexBuffer = eastl::move(Buffer);
    VertexCount = InVertexCount;
    return true;
}

bool RStaticMesh::CreateIndexBuffer(
    FRenderDevice& Device,
    const void* Indices,
    uint32_t InIndexCount,
    bool b32BitIndices,
    const char* DebugName)
{
    if (!Indices || InIndexCount == 0)
        return false;

    const uint64_t IndexStride = b32BitIndices ? sizeof(uint32_t) : sizeof(uint16_t);
    const uint64_t Size = IndexStride * InIndexCount;
    if (Size == 0 || Size > std::numeric_limits<uint32_t>::max())
        return false;

    FRenderIndexBufferDesc Desc;
    Desc.DebugName = DebugName ? FString(DebugName) : FString();
    Desc.Size = static_cast<uint32_t>(Size);
    Desc.b32BitIndices = b32BitIndices;
    return CreateIndexBuffer(Device, Desc, Indices, InIndexCount);
}

bool RStaticMesh::CreateIndexBuffer(
    FRenderDevice& Device,
    const FRenderIndexBufferDesc& Desc,
    const void* InitialData,
    uint32_t InIndexCount)
{
    FThreadContext::CheckGameThread("RStaticMesh::CreateIndexBuffer");

    TSharedPtr<FIndexBuffer> Buffer = MakeShared<FIndexBuffer>();
    if (!Buffer->Create(Device, Desc, InitialData))
        return false;

    IndexBuffer = eastl::move(Buffer);
    IndexCount = InIndexCount;
    return true;
}

void RStaticMesh::ReleaseResources()
{
    VertexBuffer.Reset();
    IndexBuffer.Reset();
    VertexCount = 0;
    IndexCount = 0;
}

bool RStaticMesh::IsValid() const
{
    return HasVertexBuffer() && VertexCount > 0;
}

void RStaticMesh::SetBounds(const FVector3f& Center, float Radius)
{
    BoundsCenter = Center;
    BoundsRadius = Radius;
    bHasBounds = Radius >= 0.0f;
}
