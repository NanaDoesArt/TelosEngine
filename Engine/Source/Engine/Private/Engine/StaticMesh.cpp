#include "Engine/StaticMesh.h"

#include "Async/ThreadContext.h"
#include "Serialization.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr uint32_t MaxMeshBufferBytes = 512u * 1024u * 1024u;

    uint32_t GetVertexFormatSize(ERenderVertexFormat Format)
    {
        switch (Format)
        {
        case ERenderVertexFormat::Float1: return 4;
        case ERenderVertexFormat::Float2: return 8;
        case ERenderVertexFormat::Float3: return 12;
        case ERenderVertexFormat::Float4: return 16;
        case ERenderVertexFormat::UInt8x4:
        case ERenderVertexFormat::UNorm8x4:
        case ERenderVertexFormat::Int16x2:
        case ERenderVertexFormat::SNorm16x2:
            return 4;
        case ERenderVertexFormat::Float16x4:
        case ERenderVertexFormat::UNorm16x4:
        case ERenderVertexFormat::Int16x4:
        case ERenderVertexFormat::SNorm16x4:
            return 8;
        case ERenderVertexFormat::Float16x2:
        case ERenderVertexFormat::UNorm16x2:
        case ERenderVertexFormat::SNorm8x4:
            return 4;
        default:
            return 0;
        }
    }

    bool IsValidVertexLayout(const FRenderVertexLayout& Layout)
    {
        if (!Layout.IsValid())
            return false;

        for (uint8_t Index = 0; Index < Layout.AttributeCount; ++Index)
        {
            const FRenderVertexAttribute& Attribute = Layout.Attributes[Index];
            if (static_cast<uint8_t>(Attribute.Element)
                    > static_cast<uint8_t>(ERenderVertexElement::BlendWeights)
                || static_cast<uint8_t>(Attribute.Format)
                    > static_cast<uint8_t>(ERenderVertexFormat::SNorm8x4))
                return false;

            const uint32_t AttributeSize = GetVertexFormatSize(Attribute.Format);
            if (AttributeSize == 0
                || static_cast<uint32_t>(Attribute.Offset) + AttributeSize > Layout.Stride)
                return false;

            for (uint8_t Previous = 0; Previous < Index; ++Previous)
                if (Layout.Attributes[Previous].Element == Attribute.Element)
                    return false;
        }
        return true;
    }

    bool ValidateIndexData(
        const TArray<uint8_t>& Data,
        uint32_t IndexCount,
        bool b32BitIndices,
        uint32_t VertexCount)
    {
        if (IndexCount == 0)
            return Data.IsEmpty();

        const uint32_t IndexStride = b32BitIndices
            ? static_cast<uint32_t>(sizeof(uint32_t))
            : static_cast<uint32_t>(sizeof(uint16_t));
        const uint64_t ExpectedSize =
            static_cast<uint64_t>(IndexCount) * IndexStride;
        if (ExpectedSize != static_cast<uint64_t>(Data.Num())
            || ExpectedSize > MaxMeshBufferBytes)
            return false;

        for (uint32_t Index = 0; Index < IndexCount; ++Index)
        {
            uint32_t Value = 0;
            if (b32BitIndices)
            {
                std::memcpy(&Value,
                    Data.GetData() + static_cast<std::size_t>(Index) * IndexStride,
                    sizeof(uint32_t));
            }
            else
            {
                uint16_t SmallValue = 0;
                std::memcpy(&SmallValue,
                    Data.GetData() + static_cast<std::size_t>(Index) * IndexStride,
                    sizeof(uint16_t));
                Value = SmallValue;
            }
            if (Value >= VertexCount)
                return false;
        }
        return true;
    }
}

RStaticMesh::~RStaticMesh()
{
    ReleaseResources();
}

bool RStaticMesh::SetVertexData(
    const FRenderVertexLayout& Layout,
    const void* Vertices,
    uint32_t InVertexCount,
    const char* DebugName)
{
    FThreadContext::CheckGameThread("RStaticMesh::SetVertexData");
    if (!IsValidVertexLayout(Layout) || !Vertices || InVertexCount == 0)
        return false;

    const uint64_t Size = static_cast<uint64_t>(Layout.Stride) * InVertexCount;
    if (Size == 0 || Size > MaxMeshBufferBytes
        || Size > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        return false;

    if (IndexCount > 0
        && !ValidateIndexData(IndexData, IndexCount, b32BitIndices, InVertexCount))
        return false;

    TArray<uint8_t> NewData;
    NewData.SetNum(static_cast<int32_t>(Size));
    std::memcpy(NewData.GetData(), Vertices, static_cast<std::size_t>(Size));

    ReleaseResources();
    VertexLayout = Layout;
    VertexCount = InVertexCount;
    VertexData = eastl::move(NewData);
    VertexDebugName = DebugName ? FString(DebugName) : FString();
    return true;
}

bool RStaticMesh::SetIndexData(
    const void* Indices,
    uint32_t InIndexCount,
    bool bIn32BitIndices,
    const char* DebugName)
{
    FThreadContext::CheckGameThread("RStaticMesh::SetIndexData");
    if (!Indices || InIndexCount == 0 || VertexCount == 0)
        return false;

    const uint32_t IndexStride = bIn32BitIndices
        ? static_cast<uint32_t>(sizeof(uint32_t))
        : static_cast<uint32_t>(sizeof(uint16_t));
    const uint64_t Size = static_cast<uint64_t>(IndexStride) * InIndexCount;
    if (Size == 0 || Size > MaxMeshBufferBytes
        || Size > static_cast<uint64_t>(TArray<uint8_t>::MaxSize))
        return false;

    TArray<uint8_t> NewData;
    NewData.SetNum(static_cast<int32_t>(Size));
    std::memcpy(NewData.GetData(), Indices, static_cast<std::size_t>(Size));
    if (!ValidateIndexData(NewData, InIndexCount, bIn32BitIndices, VertexCount))
        return false;

    ReleaseResources();
    IndexData = eastl::move(NewData);
    IndexCount = InIndexCount;
    b32BitIndices = bIn32BitIndices;
    IndexDebugName = DebugName ? FString(DebugName) : FString();
    return true;
}

void RStaticMesh::ClearIndexData()
{
    FThreadContext::CheckGameThread("RStaticMesh::ClearIndexData");
    IndexBuffer.Reset();
    IndexData.Empty();
    IndexCount = 0;
    IndexDebugName.Empty();
}

bool RStaticMesh::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexLayout& Layout,
    const void* Vertices,
    uint32_t InVertexCount,
    const char* DebugName)
{
    return SetVertexData(Layout, Vertices, InVertexCount, DebugName)
        && InitializeResources(Device);
}

bool RStaticMesh::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexBufferDesc& Desc,
    const void* InitialData,
    uint32_t InVertexCount)
{
    if (!Desc.IsValid() || !InitialData
        || static_cast<uint64_t>(Desc.Layout.Stride) * InVertexCount != Desc.Size)
        return false;

    return SetVertexData(
            Desc.Layout, InitialData, InVertexCount, Desc.DebugName.CStr())
        && InitializeResources(Device);
}

bool RStaticMesh::CreateIndexBuffer(
    FRenderDevice& Device,
    const void* Indices,
    uint32_t InIndexCount,
    bool bIn32BitIndices,
    const char* DebugName)
{
    return SetIndexData(Indices, InIndexCount, bIn32BitIndices, DebugName)
        && InitializeResources(Device);
}

bool RStaticMesh::CreateIndexBuffer(
    FRenderDevice& Device,
    const FRenderIndexBufferDesc& Desc,
    const void* InitialData,
    uint32_t InIndexCount)
{
    const uint32_t IndexStride = Desc.b32BitIndices
        ? static_cast<uint32_t>(sizeof(uint32_t))
        : static_cast<uint32_t>(sizeof(uint16_t));
    if (!Desc.IsValid() || !InitialData
        || static_cast<uint64_t>(IndexStride) * InIndexCount != Desc.Size)
        return false;

    return SetIndexData(
            InitialData, InIndexCount, Desc.b32BitIndices, Desc.DebugName.CStr())
        && InitializeResources(Device);
}

bool RStaticMesh::InitializeResources(FRenderDevice& Device)
{
    FThreadContext::CheckGameThread("RStaticMesh::InitializeResources");
    if (!ValidateSourceGeometry())
        return false;

    if (HasVertexBuffer() && (IndexCount == 0 || HasIndexBuffer()))
        return true;

    FRenderVertexBufferDesc VertexDesc;
    VertexDesc.Size = static_cast<uint32_t>(VertexData.Num());
    VertexDesc.Layout = VertexLayout;
    VertexDesc.DebugName = VertexDebugName.IsEmpty()
        ? GetAssetPath() : VertexDebugName;

    TSharedPtr<FVertexBuffer> NewVertexBuffer = MakeShared<FVertexBuffer>();
    if (!NewVertexBuffer->Create(Device, VertexDesc, VertexData.GetData()))
        return false;

    TSharedPtr<FIndexBuffer> NewIndexBuffer;
    if (IndexCount > 0)
    {
        FRenderIndexBufferDesc IndexDesc;
        IndexDesc.Size = static_cast<uint32_t>(IndexData.Num());
        IndexDesc.b32BitIndices = b32BitIndices;
        IndexDesc.DebugName = IndexDebugName.IsEmpty()
            ? GetAssetPath() : IndexDebugName;

        NewIndexBuffer = MakeShared<FIndexBuffer>();
        if (!NewIndexBuffer->Create(Device, IndexDesc, IndexData.GetData()))
            return false;
    }

    VertexBuffer = eastl::move(NewVertexBuffer);
    IndexBuffer = eastl::move(NewIndexBuffer);
    return true;
}

void RStaticMesh::ReleaseResources()
{
    FThreadContext::CheckGameThread("RStaticMesh::ReleaseResources");
    VertexBuffer.Reset();
    IndexBuffer.Reset();
}

bool RStaticMesh::HasSourceGeometry() const
{
    return ValidateSourceGeometry();
}

bool RStaticMesh::ValidateSourceGeometry() const
{
    if (!IsValidVertexLayout(VertexLayout) || VertexCount == 0
        || VertexData.IsEmpty())
        return false;

    const uint64_t VertexBytes =
        static_cast<uint64_t>(VertexLayout.Stride) * VertexCount;
    if (VertexBytes != static_cast<uint64_t>(VertexData.Num())
        || VertexBytes > MaxMeshBufferBytes)
        return false;

    return ValidateIndexData(IndexData, IndexCount, b32BitIndices, VertexCount);
}

bool RStaticMesh::IsValid() const
{
    return HasVertexBuffer() && VertexCount > 0
        && (IndexCount == 0 || HasIndexBuffer());
}

void RStaticMesh::SetBounds(const FVector3f& Center, float Radius)
{
    FThreadContext::CheckGameThread("RStaticMesh::SetBounds");
    bHasBounds = std::isfinite(Center.X) && std::isfinite(Center.Y)
        && std::isfinite(Center.Z) && std::isfinite(Radius) && Radius >= 0.0f;
    BoundsCenter = bHasBounds ? Center : FVector3f::ZeroVector;
    BoundsRadius = bHasBounds ? Radius : 0.0f;
}

void RStaticMesh::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    if (Ar.IsError())
        return;

    if (Ar.IsSaving()
        && (!ValidateSourceGeometry()
            || VertexCount > Ar.GetMaxContainerElements()
            || IndexCount > Ar.GetMaxContainerElements()))
    {
        Ar.SetError();
        return;
    }

    Ar << VertexLayout.Stride;
    Ar << VertexLayout.AttributeCount;
    if (Ar.IsLoading())
    {
        ReleaseResources();
        VertexData.Empty();
        IndexData.Empty();
        VertexDebugName.Empty();
        IndexDebugName.Empty();
        if (VertexLayout.AttributeCount > FRenderVertexLayout::MaxAttributes)
        {
            Ar.SetError();
            return;
        }
    }

    for (uint8_t Index = 0;
         Index < VertexLayout.AttributeCount && !Ar.IsError(); ++Index)
    {
        FRenderVertexAttribute& Attribute = VertexLayout.Attributes[Index];
        Ar << Attribute.Element;
        Ar << Attribute.Format;
        Ar << Attribute.Offset;
    }

    Ar << VertexCount;
    uint32_t VertexByteCount = Ar.IsSaving()
        ? static_cast<uint32_t>(VertexData.Num()) : 0;
    Ar << VertexByteCount;
    if (Ar.IsError())
        return;

    if (Ar.IsLoading())
    {
        const uint64_t ExpectedSize =
            static_cast<uint64_t>(VertexLayout.Stride) * VertexCount;
        if (VertexCount == 0
            || VertexCount > Ar.GetMaxContainerElements()
            || ExpectedSize == 0 || ExpectedSize != VertexByteCount
            || VertexByteCount > MaxMeshBufferBytes
            || VertexByteCount > static_cast<uint32_t>(TArray<uint8_t>::MaxSize))
        {
            Ar.SetError();
            return;
        }
        VertexData.SetNum(static_cast<int32_t>(VertexByteCount));
    }
    else if (VertexByteCount != static_cast<uint32_t>(VertexData.Num()))
    {
        Ar.SetError();
        return;
    }
    if (VertexByteCount > 0)
        Ar.SerializeBytes(VertexData.GetData(), VertexByteCount);

    Ar << IndexCount;
    Ar << b32BitIndices;
    uint32_t IndexByteCount = Ar.IsSaving()
        ? static_cast<uint32_t>(IndexData.Num()) : 0;
    Ar << IndexByteCount;
    if (Ar.IsError())
        return;

    if (Ar.IsLoading())
    {
        const uint64_t ExpectedSize =
            static_cast<uint64_t>(IndexCount)
            * (b32BitIndices ? sizeof(uint32_t) : sizeof(uint16_t));
        if (IndexCount > Ar.GetMaxContainerElements()
            || ExpectedSize != IndexByteCount
            || IndexByteCount > MaxMeshBufferBytes
            || IndexByteCount > static_cast<uint32_t>(TArray<uint8_t>::MaxSize))
        {
            Ar.SetError();
            return;
        }
        if (IndexByteCount > 0)
            IndexData.SetNum(static_cast<int32_t>(IndexByteCount));
    }
    else if (IndexByteCount != static_cast<uint32_t>(IndexData.Num()))
    {
        Ar.SetError();
        return;
    }
    if (IndexByteCount > 0)
        Ar.SerializeBytes(IndexData.GetData(), IndexByteCount);

    Ar << bHasBounds;
    Ar << BoundsCenter.X;
    Ar << BoundsCenter.Y;
    Ar << BoundsCenter.Z;
    Ar << BoundsRadius;

    if (Ar.IsLoading() && !Ar.IsError())
    {
        if (!ValidateSourceGeometry()
            || (bHasBounds
                && (!std::isfinite(BoundsCenter.X)
                    || !std::isfinite(BoundsCenter.Y)
                    || !std::isfinite(BoundsCenter.Z)
                    || !std::isfinite(BoundsRadius)
                    || BoundsRadius < 0.0f)))
        {
            Ar.SetError();
            return;
        }
        if (!bHasBounds)
        {
            BoundsCenter = FVector3f::ZeroVector;
            BoundsRadius = 0.0f;
        }
    }
}
