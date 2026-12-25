#include "RenderCore/GPUResources.h"
#include "RenderCore/Texture.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderStateConversions.h"
#include "Logging/Log.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <mutex>
#include <vector>

namespace
{
    bool CopyBufferAndWait(
        IRHIDevice& Device,
        IRHIBuffer& Destination,
        uint64_t DestinationOffset,
        IRHIBuffer& Source,
        uint64_t SourceOffset,
        uint64_t Size,
        ERHIResourceState SourceBefore,
        ERHIResourceState SourceCopyState,
        ERHIResourceState SourceAfter,
        ERHIResourceState DestinationBefore,
        ERHIResourceState DestinationCopyState,
        ERHIResourceState DestinationAfter)
    {
        IRHICommandQueue* Queue = Device.GetCommandQueue(ERHICommandQueueType::Graphics);
        TUniquePtr<IRHICommandAllocator> Allocator =
            Device.CreateCommandAllocator(ERHICommandQueueType::Graphics);
        TUniquePtr<IRHIFence> Fence = Device.CreateFence();
        if (!Queue || !Allocator.IsValid() || !Fence.IsValid())
            return false;

        TUniquePtr<IRHICommandList> CommandList =
            Device.CreateCommandList(ERHICommandQueueType::Graphics, *Allocator);
        if (!CommandList.IsValid() || !CommandList->Begin())
            return false;

        FRHIResourceBarrierDesc Barriers[2]{};
        uint32_t BarrierCount = 0;
        if (SourceBefore != SourceCopyState)
        {
            Barriers[BarrierCount].Resource = &Source;
            Barriers[BarrierCount].Before = SourceBefore;
            Barriers[BarrierCount].After = SourceCopyState;
            ++BarrierCount;
        }
        if (DestinationBefore != DestinationCopyState)
        {
            Barriers[BarrierCount].Resource = &Destination;
            Barriers[BarrierCount].Before = DestinationBefore;
            Barriers[BarrierCount].After = DestinationCopyState;
            ++BarrierCount;
        }
        if (BarrierCount && !CommandList->ResourceBarrier(Barriers, BarrierCount))
            return false;
        if (!CommandList->CopyBuffer(
                Destination, DestinationOffset, Source, SourceOffset, Size))
        {
            return false;
        }

        BarrierCount = 0;
        if (SourceCopyState != SourceAfter)
        {
            Barriers[BarrierCount].Resource = &Source;
            Barriers[BarrierCount].Before = SourceCopyState;
            Barriers[BarrierCount].After = SourceAfter;
            ++BarrierCount;
        }
        if (DestinationCopyState != DestinationAfter)
        {
            Barriers[BarrierCount].Resource = &Destination;
            Barriers[BarrierCount].Before = DestinationCopyState;
            Barriers[BarrierCount].After = DestinationAfter;
            ++BarrierCount;
        }
        if ((BarrierCount && !CommandList->ResourceBarrier(Barriers, BarrierCount))
            || !CommandList->End())
        {
            return false;
        }

        FRHIQueueSubmitDesc Submit;
        Submit.CommandLists.Add(CommandList.Get());
        FRHIQueueFencePoint Signal;
        Signal.Fence = Fence.Get();
        Signal.Value = 1;
        Submit.Signals.Add(Signal);
        return RHIIsSuccess(Queue->Submit(Submit))
            && RHIIsSuccess(Fence->Wait(1, UINT64_MAX));
    }

    bool TransitionBufferAndWait(
        IRHIDevice& Device,
        IRHIBuffer& Buffer,
        ERHIResourceState Before,
        ERHIResourceState After)
    {
        IRHICommandQueue* Queue = Device.GetCommandQueue(ERHICommandQueueType::Graphics);
        TUniquePtr<IRHICommandAllocator> Allocator =
            Device.CreateCommandAllocator(ERHICommandQueueType::Graphics);
        TUniquePtr<IRHIFence> Fence = Device.CreateFence();
        if (!Queue || !Allocator.IsValid() || !Fence.IsValid())
            return false;
        TUniquePtr<IRHICommandList> CommandList =
            Device.CreateCommandList(ERHICommandQueueType::Graphics, *Allocator);
        if (!CommandList.IsValid() || !CommandList->Begin())
            return false;

        FRHIResourceBarrierDesc Barrier;
        Barrier.Resource = &Buffer;
        Barrier.Before = Before;
        Barrier.After = After;
        if (!CommandList->ResourceBarrier(&Barrier, 1) || !CommandList->End())
            return false;

        FRHIQueueSubmitDesc Submit;
        Submit.CommandLists.Add(CommandList.Get());
        FRHIQueueFencePoint Signal;
        Signal.Fence = Fence.Get();
        Signal.Value = 1;
        Submit.Signals.Add(Signal);
        return RHIIsSuccess(Queue->Submit(Submit))
            && RHIIsSuccess(Fence->Wait(1, UINT64_MAX));
    }

    ERHIResourceBindingType ToBindingType(ERenderShaderParameterKind Kind)
    {
        switch (Kind)
        {
        case ERenderShaderParameterKind::Uniform:
        case ERenderShaderParameterKind::UniformBuffer:
            return ERHIResourceBindingType::ConstantBuffer;
        case ERenderShaderParameterKind::Texture:
            return ERHIResourceBindingType::SampledTexture;
        case ERenderShaderParameterKind::Sampler:
            return ERHIResourceBindingType::Sampler;
        case ERenderShaderParameterKind::StorageTexture:
            return ERHIResourceBindingType::StorageTexture;
        case ERenderShaderParameterKind::StorageBuffer:
            return ERHIResourceBindingType::StorageBuffer;
        default:
            return ERHIResourceBindingType::ConstantBuffer;
        }
    }

    bool IsUniformParameter(ERenderShaderParameterKind Kind)
    {
        return Kind == ERenderShaderParameterKind::Uniform
            || Kind == ERenderShaderParameterKind::UniformBuffer;
    }

    bool IsTextureParameter(ERenderShaderParameterKind Kind)
    {
        return Kind == ERenderShaderParameterKind::Texture
            || Kind == ERenderShaderParameterKind::Sampler;
    }

    uint32_t HashShaderName(const char* Name)
    {
        uint32_t Hash = 2166136261u;
        if (Name)
        {
            for (const unsigned char* Cursor = reinterpret_cast<const unsigned char*>(Name);
                 *Cursor; ++Cursor)
            {
                Hash ^= *Cursor;
                Hash *= 16777619u;
            }
        }
        return Hash;
    }

    bool ComputeUniformUploadSize(
        const FShaderProgramParameter& Parameter,
        uint16_t Count,
        uint32_t& OutSize)
    {
        OutSize = 0;
        if (Count == 0 || !Parameter.bUsed
            || Parameter.Kind != ERenderShaderParameterKind::Uniform)
        {
            return false;
        }

        const uint32_t ArrayCount = Parameter.ArrayCount > 0
            ? Parameter.ArrayCount : 1u;
        if (Count > ArrayCount || Parameter.Size == 0
            || Parameter.Size % ArrayCount != 0)
        {
            return false;
        }

        uint64_t Size = Parameter.Size;
        if (ArrayCount > 1)
            Size = (Size / ArrayCount) * Count;
        if (Size == 0 || Size > std::numeric_limits<uint32_t>::max())
            return false;

        OutSize = static_cast<uint32_t>(Size);
        return true;
    }

    ERHIBufferFormat ToRHIBufferFormat(
        ERenderShaderScalarType ScalarType,
        uint8_t ComponentCount)
    {
        if (ComponentCount == 0 || ComponentCount > 4)
            return ERHIBufferFormat::Unknown;

        const uint8_t Index = static_cast<uint8_t>(ComponentCount - 1);
        switch (ScalarType)
        {
        case ERenderShaderScalarType::Float:
            return static_cast<ERHIBufferFormat>(
                static_cast<uint8_t>(ERHIBufferFormat::R32Float) + Index);
        case ERenderShaderScalarType::Int:
            return static_cast<ERHIBufferFormat>(
                static_cast<uint8_t>(ERHIBufferFormat::R32SInt) + Index);
        case ERenderShaderScalarType::UInt:
            return static_cast<ERHIBufferFormat>(
                static_cast<uint8_t>(ERHIBufferFormat::R32UInt) + Index);
        default:
            return ERHIBufferFormat::Unknown;
        }
    }

    bool ConfigureStorageBufferBinding(
        const FShaderProgramParameter& Parameter,
        FRHIResourceBindingDesc& Binding)
    {
        switch (Parameter.Dimension)
        {
        case ERenderShaderResourceDimension::TypedBuffer:
            Binding.BufferViewType = ERHIBufferViewType::Typed;
            Binding.BufferFormat = ToRHIBufferFormat(
                Parameter.ScalarType, Parameter.ComponentCount);
            if (Binding.BufferFormat == ERHIBufferFormat::Unknown)
                return false;
            break;
        case ERenderShaderResourceDimension::StructuredBuffer:
            Binding.BufferViewType = ERHIBufferViewType::Structured;
            Binding.StructureStride = Parameter.ElementStride;
            if (Binding.StructureStride == 0)
                return false;
            break;
        case ERenderShaderResourceDimension::ByteAddressBuffer:
            Binding.BufferViewType = ERHIBufferViewType::ByteAddress;
            break;
        default:
            return false;
        }

        switch (Parameter.Access)
        {
        case ERenderShaderParameterAccess::ReadOnly:
            Binding.Access = ERHIAccess::Read;
            break;
        case ERenderShaderParameterAccess::WriteOnly:
            Binding.Access = ERHIAccess::Write;
            break;
        case ERenderShaderParameterAccess::ReadWrite:
        case ERenderShaderParameterAccess::None:
        default:
            Binding.Access = ERHIAccess::ReadWrite;
            break;
        }
        return true;
    }
}

struct FGeometryBufferPool::FImplementation
{
    struct FFreeRange
    {
        uint64_t Offset = 0;
        uint64_t Size = 0;
    };

    struct FPage
    {
        TUniquePtr<IRHIBuffer> Buffer;
        uint64_t Capacity = 0;
        ERHIResourceState State = ERHIResourceState::Common;
        bool bUsable = true;
        std::vector<FFreeRange> FreeRanges;
    };

    static constexpr uint64_t DefaultPageSize = 4ull * 1024ull * 1024ull;
    static constexpr uint64_t PageSizeAlignment = 64ull * 1024ull;

    IRHIDevice* Device = nullptr;
    mutable std::mutex Mutex;
    std::vector<FPage> VertexPages;
    std::vector<FPage> IndexPages;
    bool bShutdown = false;
};

FGeometryBufferPool::FGeometryBufferPool()
    : Implementation(MakeUnique<FImplementation>())
{
}

FGeometryBufferPool::~FGeometryBufferPool()
{
    Shutdown();
}

bool FGeometryBufferPool::Initialize(FRenderDevice& Device)
{
    if (!Implementation.IsValid())
        Implementation = MakeUnique<FImplementation>();
    if (!Implementation.IsValid())
        return false;

    std::lock_guard<std::mutex> Lock(Implementation->Mutex);
    if (Implementation->bShutdown)
        return false;
    if (Implementation->Device)
        return Implementation->Device == Device.GetRHI();

    Implementation->Device = Device.GetRHI();
    return Device.IsInitialized() && Implementation->Device != nullptr;
}

void FGeometryBufferPool::Shutdown()
{
    if (!Implementation.IsValid())
        return;

    std::lock_guard<std::mutex> Lock(Implementation->Mutex);
    if (Implementation->bShutdown)
        return;

    // FRenderDevice calls this only after its queues have become idle and
    // before destroying the native device. Outstanding mesh handles retain
    // the pool object but see invalid buffers after this point.
    Implementation->VertexPages.clear();
    Implementation->IndexPages.clear();
    Implementation->Device = nullptr;
    Implementation->bShutdown = true;
}

bool FGeometryBufferPool::AllocateVertex(
    const FRenderVertexBufferDesc& Desc,
    const void* InitialData,
    FAllocation& OutAllocation)
{
    OutAllocation = FAllocation{};
    if (!Desc.IsValid() || !InitialData)
        return false;

    return Allocate(
        true, Desc.Size, 16, InitialData,
        ERHIResourceState::VertexBuffer, OutAllocation);
}

bool FGeometryBufferPool::AllocateIndex(
    const FRenderIndexBufferDesc& Desc,
    const void* InitialData,
    FAllocation& OutAllocation)
{
    OutAllocation = FAllocation{};
    if (!Desc.IsValid() || !InitialData)
        return false;

    const uint64_t IndexAlignment = Desc.b32BitIndices ? 4ull : 2ull;
    return Allocate(
        false, Desc.Size, IndexAlignment, InitialData,
        ERHIResourceState::IndexBuffer, OutAllocation);
}

bool FGeometryBufferPool::Allocate(
    bool bVertexBuffer,
    uint64_t Size,
    uint64_t Alignment,
    const void* InitialData,
    ERHIResourceState FinalState,
    FAllocation& OutAllocation)
{
    OutAllocation = FAllocation{};
    if (Size == 0 || !InitialData || Alignment == 0 || !Implementation.IsValid())
        return false;

    std::lock_guard<std::mutex> Lock(Implementation->Mutex);
    IRHIDevice* NativeDevice = Implementation->Device;
    if (Implementation->bShutdown || !NativeDevice)
        return false;

    std::vector<FImplementation::FPage>& Pages = bVertexBuffer
        ? Implementation->VertexPages : Implementation->IndexPages;

    const auto TryAlignUp = [](uint64_t Value, uint64_t Align, uint64_t& OutValue)
    {
        if (Align == 0 || Value > std::numeric_limits<uint64_t>::max() - (Align - 1))
            return false;
        OutValue = ((Value + Align - 1) / Align) * Align;
        return true;
    };

    uint32_t SelectedPageIndex = 0xffffffffu;
    uint64_t SelectedOffset = 0;

    const auto TryReserve = [&](FImplementation::FPage& Page, uint64_t& OutOffset)
    {
        for (size_t RangeIndex = 0; RangeIndex < Page.FreeRanges.size(); ++RangeIndex)
        {
            FImplementation::FFreeRange& Range = Page.FreeRanges[RangeIndex];
            uint64_t AlignedOffset = 0;
            if (!TryAlignUp(Range.Offset, Alignment, AlignedOffset))
                continue;

            const uint64_t PrefixSize = AlignedOffset - Range.Offset;
            if (PrefixSize > Range.Size || Size > Range.Size - PrefixSize)
                continue;

            const uint64_t AllocationEnd = AlignedOffset + Size;
            const uint64_t RangeEnd = Range.Offset + Range.Size;
            const uint64_t SuffixSize = RangeEnd - AllocationEnd;

            if (PrefixSize != 0 && SuffixSize != 0)
            {
                Range.Size = PrefixSize;
                Page.FreeRanges.insert(
                    Page.FreeRanges.begin() + static_cast<std::ptrdiff_t>(RangeIndex + 1),
                    FImplementation::FFreeRange{AllocationEnd, SuffixSize});
            }
            else if (PrefixSize != 0)
            {
                Range.Size = PrefixSize;
            }
            else if (SuffixSize != 0)
            {
                Range.Offset = AllocationEnd;
                Range.Size = SuffixSize;
            }
            else
            {
                Page.FreeRanges.erase(
                    Page.FreeRanges.begin() + static_cast<std::ptrdiff_t>(RangeIndex));
            }

            OutOffset = AlignedOffset;
            return true;
        }
        return false;
    };

    for (uint32_t PageIndex = 0;
        PageIndex < static_cast<uint32_t>(Pages.size());
        ++PageIndex)
    {
        FImplementation::FPage& Page = Pages[PageIndex];
        if (Page.bUsable && Page.Buffer.IsValid() && TryReserve(Page, SelectedOffset))
        {
            SelectedPageIndex = PageIndex;
            break;
        }
    }

    if (SelectedPageIndex == 0xffffffffu)
    {
        uint64_t AlignedSize = 0;
        if (!TryAlignUp(Size, FImplementation::PageSizeAlignment, AlignedSize))
            return false;
        const uint64_t PageCapacity = std::max(
            FImplementation::DefaultPageSize, AlignedSize);
        FRHIBufferCreateDesc PageDesc;
        PageDesc.Size = PageCapacity;
        PageDesc.Usage = (bVertexBuffer
            ? ERHIBufferUsageFlags::Vertex
            : ERHIBufferUsageFlags::Index)
            | ERHIBufferUsageFlags::TransferDestination;
        PageDesc.DebugName = bVertexBuffer
            ? "RenderCoreGeometryVertexPage"
            : "RenderCoreGeometryIndexPage";

        FImplementation::FPage NewPage;
        NewPage.Capacity = PageCapacity;
        NewPage.Buffer = NativeDevice->CreateBuffer(PageDesc);
        if (!NewPage.Buffer.IsValid() || !NewPage.Buffer->IsValid())
            return false;
        NewPage.FreeRanges.push_back({0, PageCapacity});
        Pages.emplace_back(eastl::move(NewPage));

        SelectedPageIndex = static_cast<uint32_t>(Pages.size() - 1);
        if (!TryReserve(Pages.back(), SelectedOffset))
            return false;
    }

    FImplementation::FPage& Page = Pages[SelectedPageIndex];

    FRHIBufferCreateDesc UploadDesc;
    UploadDesc.Size = Size;
    UploadDesc.Usage = ERHIBufferUsageFlags::TransferSource;
    UploadDesc.bHostVisible = true;
    UploadDesc.DebugName = bVertexBuffer
        ? "RenderCoreGeometryVertexUpload"
        : "RenderCoreGeometryIndexUpload";

    TUniquePtr<IRHIBuffer> UploadBuffer = NativeDevice->CreateBuffer(UploadDesc);
    if (!UploadBuffer.IsValid() || !UploadBuffer->IsValid()
        || !UploadBuffer->Update(0, InitialData, Size)
        || !CopyBufferAndWait(
            *NativeDevice,
            *Page.Buffer, SelectedOffset,
            *UploadBuffer, 0, Size,
            ERHIResourceState::Common,
            ERHIResourceState::Common,
            ERHIResourceState::Common,
            Page.State,
            ERHIResourceState::CopyDestination,
            FinalState))
    {
        // A failed submit/wait can leave the resource state uncertain. Do not
        // risk reusing this page; other allocations already in it remain valid.
        Page.bUsable = false;
        return false;
    }

    Page.State = FinalState;
    OutAllocation.PageIndex = SelectedPageIndex;
    OutAllocation.Offset = SelectedOffset;
    OutAllocation.Size = Size;
    return true;
}

void FGeometryBufferPool::ReleaseVertex(const FAllocation& Allocation)
{
    Release(true, Allocation);
}

void FGeometryBufferPool::ReleaseIndex(const FAllocation& Allocation)
{
    Release(false, Allocation);
}

void FGeometryBufferPool::Release(
    bool bVertexBuffer,
    const FAllocation& Allocation)
{
    if (!Allocation.IsValid() || !Implementation.IsValid())
        return;

    std::lock_guard<std::mutex> Lock(Implementation->Mutex);
    if (Implementation->bShutdown)
        return;

    std::vector<FImplementation::FPage>& Pages = bVertexBuffer
        ? Implementation->VertexPages : Implementation->IndexPages;
    if (Allocation.PageIndex >= Pages.size())
        return;

    FImplementation::FPage& Page = Pages[Allocation.PageIndex];
    if (!Page.bUsable || !Page.Buffer.IsValid()
        || Allocation.Offset > Page.Capacity
        || Allocation.Size > Page.Capacity - Allocation.Offset)
    {
        return;
    }

    auto It = std::lower_bound(
        Page.FreeRanges.begin(), Page.FreeRanges.end(), Allocation.Offset,
        [](const FImplementation::FFreeRange& Range, uint64_t Offset)
        {
            return Range.Offset < Offset;
        });
    It = Page.FreeRanges.insert(
        It, FImplementation::FFreeRange{Allocation.Offset, Allocation.Size});

    if (It != Page.FreeRanges.begin())
    {
        auto Previous = It - 1;
        if (Previous->Offset + Previous->Size == It->Offset)
        {
            Previous->Size += It->Size;
            It = Page.FreeRanges.erase(It);
            It = Previous;
        }
    }

    auto Next = It + 1;
    if (Next != Page.FreeRanges.end()
        && It->Offset + It->Size == Next->Offset)
    {
        It->Size += Next->Size;
        Page.FreeRanges.erase(Next);
    }
}

IRHIBuffer* FGeometryBufferPool::GetVertexBuffer(const FAllocation& Allocation) const
{
    return GetBuffer(true, Allocation);
}

IRHIBuffer* FGeometryBufferPool::GetIndexBuffer(const FAllocation& Allocation) const
{
    return GetBuffer(false, Allocation);
}

IRHIBuffer* FGeometryBufferPool::GetBuffer(
    bool bVertexBuffer,
    const FAllocation& Allocation) const
{
    if (!Allocation.IsValid() || !Implementation.IsValid())
        return nullptr;

    std::lock_guard<std::mutex> Lock(Implementation->Mutex);
    if (Implementation->bShutdown)
        return nullptr;

    const std::vector<FImplementation::FPage>& Pages = bVertexBuffer
        ? Implementation->VertexPages : Implementation->IndexPages;
    if (Allocation.PageIndex >= Pages.size())
        return nullptr;

    const FImplementation::FPage& Page = Pages[Allocation.PageIndex];
    return Page.Buffer.IsValid() ? Page.Buffer.Get() : nullptr;
}

FVertexBuffer::~FVertexBuffer()
{
    Destroy();
}

FIndexBuffer::~FIndexBuffer()
{
    Destroy();
}

FVertexBuffer::FVertexBuffer(FVertexBuffer&& Other) noexcept
    : Desc(eastl::move(Other.Desc))
    , Pool(eastl::move(Other.Pool))
    , Allocation(Other.Allocation)
    , Generation(Other.Generation)
    , bValid(Other.bValid)
{
    Other.Allocation = FGeometryBufferPool::FAllocation{};
    Other.bValid = false;
    ++Other.Generation;
}

FVertexBuffer& FVertexBuffer::operator=(FVertexBuffer&& Other) noexcept
{
    if (this == &Other)
        return *this;

    Destroy();
    Desc = eastl::move(Other.Desc);
    Pool = eastl::move(Other.Pool);
    Allocation = Other.Allocation;
    bValid = Other.bValid;
    Other.Allocation = FGeometryBufferPool::FAllocation{};
    Other.bValid = false;
    ++Other.Generation;
    return *this;
}

FIndexBuffer::FIndexBuffer(FIndexBuffer&& Other) noexcept
    : Desc(eastl::move(Other.Desc))
    , Pool(eastl::move(Other.Pool))
    , Allocation(Other.Allocation)
    , Generation(Other.Generation)
    , bValid(Other.bValid)
{
    Other.Allocation = FGeometryBufferPool::FAllocation{};
    Other.bValid = false;
    ++Other.Generation;
}

FIndexBuffer& FIndexBuffer::operator=(FIndexBuffer&& Other) noexcept
{
    if (this == &Other)
        return *this;

    Destroy();
    Desc = eastl::move(Other.Desc);
    Pool = eastl::move(Other.Pool);
    Allocation = Other.Allocation;
    bValid = Other.bValid;
    Other.Allocation = FGeometryBufferPool::FAllocation{};
    Other.bValid = false;
    ++Other.Generation;
    return *this;
}

bool FVertexBuffer::Create(FRenderDevice& Device, const FRenderVertexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!Device.IsInitialized() || !InDesc.IsValid() || !InitialData)
        return false;

    TSharedPtr<FGeometryBufferPool> GeometryPool = Device.GeometryBufferPool;
    if (!GeometryPool.IsValid())
    {
        GeometryPool = MakeShared<FGeometryBufferPool>();
        if (!GeometryPool->Initialize(Device))
            return false;
        Device.GeometryBufferPool = GeometryPool;
    }

    FGeometryBufferPool::FAllocation NewAllocation;
    if (!GeometryPool->AllocateVertex(InDesc, InitialData, NewAllocation))
        return false;

    Desc = InDesc;
    Pool = eastl::move(GeometryPool);
    Allocation = NewAllocation;
    bValid = true;
    return true;
}

void FVertexBuffer::Destroy()
{
    bValid = false;
    if (Pool.IsValid() && Allocation.IsValid())
        Pool->ReleaseVertex(Allocation);
    Allocation = FGeometryBufferPool::FAllocation{};
    Pool.Reset();
    Desc = FRenderVertexBufferDesc();
    ++Generation;
    if (Generation == 0)
        ++Generation;
}

bool FVertexBuffer::IsValid() const
{
    return bValid && Pool.IsValid()
        && Pool->GetVertexBuffer(Allocation) != nullptr;
}

FRHIBufferView FVertexBuffer::GetView() const
{
    FRHIBufferView View;
    View.Buffer = Pool.IsValid() ? Pool->GetVertexBuffer(Allocation) : nullptr;
    View.Offset = Allocation.Offset;
    View.Size = Allocation.Size;
    View.Stride = Desc.Layout.Stride;
    return View;
}

bool FIndexBuffer::Create(FRenderDevice& Device, const FRenderIndexBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!Device.IsInitialized() || !InDesc.IsValid() || !InitialData)
        return false;

    TSharedPtr<FGeometryBufferPool> GeometryPool = Device.GeometryBufferPool;
    if (!GeometryPool.IsValid())
    {
        GeometryPool = MakeShared<FGeometryBufferPool>();
        if (!GeometryPool->Initialize(Device))
            return false;
        Device.GeometryBufferPool = GeometryPool;
    }

    FGeometryBufferPool::FAllocation NewAllocation;
    if (!GeometryPool->AllocateIndex(InDesc, InitialData, NewAllocation))
        return false;

    Desc = InDesc;
    Pool = eastl::move(GeometryPool);
    Allocation = NewAllocation;
    bValid = true;
    return true;
}

void FIndexBuffer::Destroy()
{
    bValid = false;
    if (Pool.IsValid() && Allocation.IsValid())
        Pool->ReleaseIndex(Allocation);
    Allocation = FGeometryBufferPool::FAllocation{};
    Pool.Reset();
    Desc = FRenderIndexBufferDesc();
    ++Generation;
    if (Generation == 0)
        ++Generation;
}

bool FIndexBuffer::IsValid() const
{
    return bValid && Pool.IsValid()
        && Pool->GetIndexBuffer(Allocation) != nullptr;
}

FRHIBufferView FIndexBuffer::GetView() const
{
    FRHIBufferView View;
    View.Buffer = Pool.IsValid() ? Pool->GetIndexBuffer(Allocation) : nullptr;
    View.Offset = Allocation.Offset;
    View.Size = Allocation.Size;
    return View;
}

bool FStorageBuffer::Create(FRenderDevice& InDevice, const FRHIStorageBufferDesc& InDesc, const void* InitialData)
{
    Destroy();
    if (!InDevice.IsInitialized() || !InDesc.IsValid())
        return false;

    IRHIDevice* NativeDevice = InDevice.GetRHI();
    if (!NativeDevice)
        return false;

    // Storage resources must be GPU-local. Upload/readback heaps have fixed
    // states and cannot also carry shader-storage/UAV usage on D3D12.
    Desc = InDesc;
    Desc.bHostVisible = false;
    Desc.bHostReadable = false;
    Desc.Usage = ERHIBufferUsageFlags::Storage
        | ERHIBufferUsageFlags::TransferSource
        | ERHIBufferUsageFlags::TransferDestination;
    if (Desc.bIndirectArguments)
        Desc.Usage = Desc.Usage | ERHIBufferUsageFlags::Indirect;
    Resource = NativeDevice->CreateBuffer(Desc, nullptr);
    if (!Resource.IsValid() || !Resource->IsValid())
    {
        Destroy();
        return false;
    }

    OwnerDevice = &InDevice;
    CurrentState = ERHIResourceState::Common;
    if (!InitialData
        && !TransitionBufferAndWait(
            *NativeDevice, *Resource, CurrentState,
            ERHIResourceState::UnorderedAccess))
    {
        Destroy();
        return false;
    }

    if (!InitialData)
    {
        CurrentState = ERHIResourceState::UnorderedAccess;
    }
    else
    {
        FRHIBufferCreateDesc UploadDesc;
        UploadDesc.Size = Desc.Size;
        UploadDesc.Usage = ERHIBufferUsageFlags::TransferSource;
        UploadDesc.bHostVisible = true;
        UploadDesc.DebugName = "RenderCoreStorageUpload";
        TUniquePtr<IRHIBuffer> UploadBuffer = NativeDevice->CreateBuffer(UploadDesc);
        if (!UploadBuffer.IsValid() || !UploadBuffer->IsValid()
            || !UploadBuffer->Update(0, InitialData, Desc.Size)
            || !CopyBufferAndWait(
                *NativeDevice, *Resource, 0, *UploadBuffer, 0, Desc.Size,
                ERHIResourceState::Common, ERHIResourceState::Common, ERHIResourceState::Common,
                ERHIResourceState::Common, ERHIResourceState::CopyDestination,
                ERHIResourceState::UnorderedAccess))
        {
            Destroy();
            return false;
        }
        CurrentState = ERHIResourceState::UnorderedAccess;
    }
    return true;
}

void FStorageBuffer::Destroy()
{
    Resource.Reset();
    OwnerDevice = nullptr;
    CurrentState = ERHIResourceState::Common;
    Desc = FRHIStorageBufferDesc();
    ++Generation;
    if (Generation == 0)
        ++Generation;
}

bool FStorageBuffer::IsValid() const
{
    return Resource.IsValid() && Resource->IsValid();
}

bool FStorageBuffer::Update(uint32_t Offset, const void* Data, uint32_t Size)
{
    if (!IsValid() || !OwnerDevice || !Data || !Size
        || static_cast<uint64_t>(Offset) + Size > Desc.Size)
    {
        return false;
    }

    IRHIDevice* NativeDevice = OwnerDevice->GetRHI();
    if (!NativeDevice)
        return false;

    FRHIBufferCreateDesc UploadDesc;
    UploadDesc.Size = Size;
    UploadDesc.Usage = ERHIBufferUsageFlags::TransferSource;
    UploadDesc.bHostVisible = true;
    UploadDesc.DebugName = "RenderCoreStorageUpdate";
    TUniquePtr<IRHIBuffer> UploadBuffer = NativeDevice->CreateBuffer(UploadDesc);
    return UploadBuffer.IsValid() && UploadBuffer->IsValid()
        && UploadBuffer->Update(0, Data, Size)
        && CopyBufferAndWait(
            *NativeDevice, *Resource, Offset, *UploadBuffer, 0, Size,
            ERHIResourceState::Common, ERHIResourceState::Common, ERHIResourceState::Common,
            CurrentState, ERHIResourceState::CopyDestination,
            CurrentState);
}

bool FStorageBuffer::Readback(uint32_t Offset, void* Data, uint32_t Size)
{
    if (!IsValid() || !OwnerDevice || !Data || !Size
        || static_cast<uint64_t>(Offset) + Size > Desc.Size)
    {
        return false;
    }

    IRHIDevice* NativeDevice = OwnerDevice->GetRHI();
    if (!NativeDevice)
        return false;

    FRHIBufferCreateDesc ReadbackDesc;
    ReadbackDesc.Size = Size;
    ReadbackDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
    ReadbackDesc.bHostReadable = true;
    ReadbackDesc.DebugName = "RenderCoreStorageReadback";
    TUniquePtr<IRHIBuffer> ReadbackBuffer = NativeDevice->CreateBuffer(ReadbackDesc);
    if (!ReadbackBuffer.IsValid() || !ReadbackBuffer->IsValid())
        return false;

    // FComputePass waits for its dispatch fence before callers read the buffer.
    // The GPU-local storage buffer is copied through a fixed-state readback heap.
    return CopyBufferAndWait(
            *NativeDevice, *ReadbackBuffer, 0, *Resource, Offset, Size,
            CurrentState, ERHIResourceState::CopySource,
            CurrentState,
            ERHIResourceState::CopyDestination, ERHIResourceState::CopyDestination,
            ERHIResourceState::CopyDestination)
        && ReadbackBuffer->Readback(0, Data, Size);
}

bool FShaderUniform::Create(const FShaderUniformDesc& InDesc)
{
    Destroy();
    if (!InDesc.IsValid())
        return false;
    Desc = InDesc;
    NameHash = HashShaderName(Desc.Name.CStr());
    bValid = true;
    CachedProgram = nullptr;
    CachedParameter = nullptr;
    CachedParameterVersion = 0;
    return true;
}

void FShaderUniform::Destroy()
{
    Desc = FShaderUniformDesc();
    NameHash = 0;
    bValid = false;
    CachedProgram = nullptr;
    CachedParameter = nullptr;
    CachedParameterVersion = 0;
}

bool FShaderProgram::Create(
    FRenderDevice& Device,
    const FRHIShaderModuleDesc& VertexDesc,
    const FRHIShaderModuleDesc& FragmentDesc,
    const TArray<FShaderProgramParameter>& InParameters,
    const TArray<FShaderVertexInput>& InVertexInputs,
    const TArray<FShaderCombinedSampler>& InCombinedSamplers)
{
    Destroy();
    if (!Device.IsInitialized() || !VertexDesc.IsValid() || !FragmentDesc.IsValid()
        || VertexDesc.Stage != ERHIShaderStage::Vertex
        || FragmentDesc.Stage != ERHIShaderStage::Fragment)
    {
        return false;
    }

    IRHIDevice* NativeDevice = Device.GetRHI();
    if (!NativeDevice) return false;
    VertexShader = NativeDevice->CreateShaderModule(VertexDesc);
    FragmentShader = NativeDevice->CreateShaderModule(FragmentDesc);
    if (!VertexShader.IsValid() || !FragmentShader.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore] Failed to create graphics shader modules (vertex valid={}, fragment valid={}).",
            VertexShader.IsValid(), FragmentShader.IsValid());
        Destroy();
        return false;
    }

    CombinedSamplers = InCombinedSamplers;
    if (!CreateBindings(*NativeDevice, InParameters))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore] Failed to create graphics shader resource bindings or constant buffers.");
        Destroy();
        return false;
    }

    VertexInputs = InVertexInputs;
    bCompute = false;
    bCachedValid = ComputeIsValid();
    return bCachedValid;
}

const FShaderVertexInput* FShaderProgram::FindVertexInput(ERenderVertexElement Element) const
{
    for (const FShaderVertexInput& Input : VertexInputs)
    {
        if (Input.Element == Element)
            return &Input;
    }
    return nullptr;
}

bool FShaderProgram::Create(
    FRenderDevice& Device,
    const FRHIShaderModuleDesc& ComputeDesc,
    const uint32_t InThreadGroupSize[3],
    const TArray<FShaderProgramParameter>& InParameters,
    const TArray<FShaderCombinedSampler>& InCombinedSamplers)
{
    Destroy();
    if (!Device.IsInitialized() || !ComputeDesc.IsValid() || ComputeDesc.Stage != ERHIShaderStage::Compute)
        return false;

    IRHIDevice* NativeDevice = Device.GetRHI();
    if (!NativeDevice) return false;
    ComputeShader = NativeDevice->CreateShaderModule(ComputeDesc);
    if (!ComputeShader.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[RenderCore] Failed to create compute shader module.");
        Destroy();
        return false;
    }

    bCompute = true;
    CombinedSamplers = InCombinedSamplers;
    for (uint32_t Index = 0; Index < 3; ++Index)
        ThreadGroupSize[Index] = InThreadGroupSize && InThreadGroupSize[Index] ? InThreadGroupSize[Index] : 1;

    if (!CreateBindings(*NativeDevice, InParameters))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderCore] Failed to create compute shader resource bindings or constant buffers.");
        Destroy();
        return false;
    }
    bCachedValid = ComputeIsValid();
    return bCachedValid;
}

bool FShaderProgram::CreateBindings(
    IRHIDevice& Device,
    const TArray<FShaderProgramParameter>& InParameters)
{
    Parameters = InParameters;
    ++ParameterVersion;
    if (ParameterVersion == 0)
        ++ParameterVersion;
    RebuildParameterLookup();

    // Build one resource layout per descriptor register space. A layout's
    // RegisterSpace is the engine-owned descriptor-set identity; backends map
    // it directly instead of treating the layout array index as a set number.
    std::map<uint32_t, FRHIResourceLayoutDesc> LayoutDescs;

    for (int32_t ParameterIndex = 0; ParameterIndex < Parameters.Num(); ++ParameterIndex)
    {
        FShaderProgramParameter& Parameter = Parameters[ParameterIndex];
        if (!Parameter.bUsed || Parameter.Name.IsEmpty())
            continue;

        FRHIResourceLayoutDesc& LayoutDesc = LayoutDescs[Parameter.RegisterSpace];
        if (LayoutDesc.DebugName.IsEmpty())
        {
            LayoutDesc.RegisterSpace = Parameter.RegisterSpace;
            LayoutDesc.DebugName = "ShaderProgramLayout";
        }

        const ERHIResourceBindingType Type = ToBindingType(Parameter.Kind);
        FRHIResourceBindingDesc NewBinding;
        NewBinding.RegisterSpace = Parameter.RegisterSpace;
        NewBinding.Name = Parameter.Name;
        NewBinding.Binding = Parameter.BindingIndex;
        NewBinding.BindingSlot = Parameter.BindingSlot;
        NewBinding.Type = Type;
        NewBinding.StageMask = Parameter.StageMask;
        if (Type == ERHIResourceBindingType::StorageBuffer
            && !ConfigureStorageBufferBinding(Parameter, NewBinding))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderCore] Storage buffer '{}' has unsupported or incomplete reflection "
                "(dimension={}, scalar={}, components={}, stride={}).",
                Parameter.Name.CStr(),
                static_cast<uint32_t>(Parameter.Dimension),
                static_cast<uint32_t>(Parameter.ScalarType),
                Parameter.ComponentCount,
                Parameter.ElementStride);
            return false;
        }

        // Uniform.ArrayCount describes an array member inside a constant buffer
        // (for example float4 Values[1024]), not an array of descriptors.
        // Descriptor arrays are represented by resource parameters; each
        // reflected uniform member still refers to one constant-buffer binding.
        const uint32_t ArrayCount = Parameter.ArrayCount ? Parameter.ArrayCount : 1;
        const uint32_t BindingArrayCount =
            Parameter.Kind == ERenderShaderParameterKind::Uniform ? 1u : ArrayCount;

        // Bindings are unique by (RegisterSpace, BindingIndex). BindingSlot is
        // the canonical register slot used to associate texture/sampler pairs.
        FRHIResourceBindingDesc* ExistingBinding = nullptr;
        for (FRHIResourceBindingDesc& Binding : LayoutDesc.Bindings)
        {
            if (Binding.RegisterSpace == Parameter.RegisterSpace
                && Binding.Binding == Parameter.BindingIndex)
            {
                ExistingBinding = &Binding;
                break;
            }
        }

        if (ExistingBinding)
        {
            if (ExistingBinding->Type != Type
                || ExistingBinding->ArrayCount != BindingArrayCount
                || ExistingBinding->BindingSlot != Parameter.BindingSlot
                || (Type == ERHIResourceBindingType::StorageBuffer
                    && (ExistingBinding->BufferViewType != NewBinding.BufferViewType
                        || ExistingBinding->BufferFormat != NewBinding.BufferFormat
                        || ExistingBinding->StructureStride != NewBinding.StructureStride
                        || ExistingBinding->Access != NewBinding.Access)))
            {
                TELOS_LOG(LogCore, Error,
                    "[RenderCore] Shader parameter '{}' conflicts with descriptor binding "
                    "space={} binding={} (existing type={}, array count={}, slot={}; "
                    "requested type={}, array count={}, slot={}).",
                    Parameter.Name.CStr(),
                    Parameter.RegisterSpace,
                    Parameter.BindingIndex,
                    static_cast<uint32_t>(ExistingBinding->Type),
                    ExistingBinding->ArrayCount,
                    ExistingBinding->BindingSlot,
                    static_cast<uint32_t>(Type),
                    BindingArrayCount,
                    Parameter.BindingSlot);
                return false;
            }
            ExistingBinding->StageMask |= Parameter.StageMask;
            ExistingBinding->bDynamicOffset = !bCompute && Type == ERHIResourceBindingType::ConstantBuffer;
        }
        else
        {
            NewBinding.ArrayCount = BindingArrayCount;
            NewBinding.bDynamicOffset = !bCompute && Type == ERHIResourceBindingType::ConstantBuffer;
            LayoutDesc.Bindings.Add(NewBinding);
        }

        if (IsUniformParameter(Parameter.Kind))
        {
            int32_t BufferIndex = -1;
            for (int32_t ExistingIndex = 0; ExistingIndex < UniformBuffers.Num(); ++ExistingIndex)
            {
                const FUniformBuffer& Existing = UniformBuffers[ExistingIndex];
                if (Existing.RegisterSpace == Parameter.RegisterSpace
                    && Existing.Binding == Parameter.BindingIndex)
                {
                    BufferIndex = ExistingIndex;
                    break;
                }
            }

            if (BufferIndex < 0)
            {
                BufferIndex = UniformBuffers.Num();
                FUniformBuffer& NewBuffer = UniformBuffers.Emplace();
                NewBuffer.RegisterSpace = Parameter.RegisterSpace;
                NewBuffer.Binding = Parameter.BindingIndex;
            }
            FUniformBuffer* Buffer = &UniformBuffers[BufferIndex];
            Parameter.UniformBufferIndex = BufferIndex;

            if (!Parameter.BufferName.IsEmpty())
            {
                if (!Buffer->BufferName.IsEmpty()
                    && Buffer->BufferName != Parameter.BufferName)
                {
                    return false;
                }
                Buffer->BufferName = Parameter.BufferName;
                Buffer->bPerView = Parameter.BufferName == "ViewParameters";
            }

            const uint64_t RequiredSize64 =
                static_cast<uint64_t>(Parameter.Offset) + Parameter.Size;
            if (RequiredSize64 > std::numeric_limits<uint32_t>::max())
                return false;
            const uint32_t RequiredSize =
                RequiredSize64 > 0 ? static_cast<uint32_t>(RequiredSize64) : 256u;
            if (Buffer->Size < RequiredSize)
                Buffer->Size = RequiredSize;

            // Preserve individual reflected uniforms for backends that need named
            // locations (notably compatibility OpenGL without uniform buffers).
            if (Parameter.Kind == ERenderShaderParameterKind::Uniform)
            {
                FRHIUniformDesc Uniform;
                Uniform.Name = Parameter.Name;
                Uniform.Binding = Parameter.BindingIndex;
                Uniform.Offset = Parameter.Offset;
                Uniform.Size = Parameter.Size;
                Uniform.ArrayCount = static_cast<uint16_t>(ArrayCount);
                Uniform.ComponentCount = Parameter.ComponentCount;
                Uniform.RowCount = Parameter.RowCount;
                Uniform.ColumnCount = Parameter.ColumnCount;
                Uniform.StageMask = Parameter.StageMask;
                switch (Parameter.ScalarType)
                {
                case ERenderShaderScalarType::Double: Uniform.ScalarType = ERHIUniformScalarType::Double; break;
                case ERenderShaderScalarType::Int: Uniform.ScalarType = ERHIUniformScalarType::Int; break;
                case ERenderShaderScalarType::UInt: Uniform.ScalarType = ERHIUniformScalarType::UInt; break;
                case ERenderShaderScalarType::Bool: Uniform.ScalarType = ERHIUniformScalarType::Bool; break;
                case ERenderShaderScalarType::Unknown:
                case ERenderShaderScalarType::Float:
                default: Uniform.ScalarType = ERHIUniformScalarType::Float; break;
                }

                bool bHasUniform = false;
                for (FRHIUniformDesc& Existing : LayoutDesc.Uniforms)
                {
                    if (Existing.Name == Uniform.Name)
                    {
                        if (Existing.Binding != Uniform.Binding
                            || Existing.Offset != Uniform.Offset
                            || Existing.Size != Uniform.Size
                            || Existing.ScalarType != Uniform.ScalarType
                            || Existing.ComponentCount != Uniform.ComponentCount
                            || Existing.RowCount != Uniform.RowCount
                            || Existing.ColumnCount != Uniform.ColumnCount)
                        {
                            return false;
                        }
                        Existing.StageMask |= Uniform.StageMask;
                        bHasUniform = true;
                        break;
                    }
                }
                if (!bHasUniform)
                    LayoutDesc.Uniforms.Add(Uniform);

                FNamedUniform& Named = NamedUniforms.Emplace();
                Named.Name = Parameter.Name;
                Named.RegisterSpace = Parameter.RegisterSpace;
                Named.Binding = Parameter.BindingIndex;
                Named.Offset = Parameter.Offset;
                Named.Size = Parameter.Size;

                FShaderUniformDesc UniformDesc;
                UniformDesc.Name = Parameter.Name;
                UniformDesc.Count = static_cast<uint16_t>(ArrayCount);
                if (!Named.Uniform.Create(UniformDesc))
                    return false;
            }
        }
        else
        {
            bool bExists = false;
            for (const FResourceBinding& Existing : ResourceBindings)
            {
                if (Existing.RegisterSpace == Parameter.RegisterSpace
                    && Existing.Binding == Parameter.BindingIndex)
                {
                    bExists = true;
                    break;
                }
            }

            if (!bExists)
            {
                FResourceBinding Resource;
                Resource.Name = Parameter.Name;
                Resource.Type = Type;
                Resource.RegisterSpace = Parameter.RegisterSpace;
                Resource.Binding = Parameter.BindingIndex;
                Resource.BindingSlot = Parameter.BindingSlot;
                ResourceBindings.Add(Resource);
            }

            if (IsTextureParameter(Parameter.Kind))
            {
                FNamedUniform& Named = NamedUniforms.Emplace();
                Named.Name = Parameter.Name;
                Named.RegisterSpace = Parameter.RegisterSpace;
                Named.Binding = Parameter.BindingIndex;

                FShaderUniformDesc UniformDesc;
                UniformDesc.Name = Parameter.Name;
                UniformDesc.Count = static_cast<uint16_t>(ArrayCount);
                if (!Named.Uniform.Create(UniformDesc))
                    return false;
            }
        }
    }

    RebuildNamedUniformLookup();

    for (FNamedUniform& Named : NamedUniforms)
    {
        FShaderUniform& Uniform = Named.Uniform;
        Uniform.CachedProgram = this;
        Uniform.CachedParameter = FindParameter(Uniform.GetDesc().Name.CStr());
        Uniform.CachedParameterVersion = ParameterVersion;
    }

    for (const FShaderCombinedSampler& Combined : CombinedSamplers)
    {
        const FShaderProgramParameter* TextureParameter = FindParameter(Combined.TextureName.CStr());
        const FShaderProgramParameter* SamplerParameter = FindParameter(Combined.SamplerName.CStr());
        if (!TextureParameter || !SamplerParameter
            || TextureParameter->Kind != ERenderShaderParameterKind::Texture
            || SamplerParameter->Kind != ERenderShaderParameterKind::Sampler)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderCore] Invalid combined sampler mapping '{}'.", Combined.CombinedName.CStr());
            return false;
        }

        FRHICombinedSamplerDesc Mapping;
        Mapping.TextureName = Combined.TextureName;
        Mapping.SamplerName = Combined.SamplerName;
        Mapping.CombinedName = Combined.CombinedName;
        Mapping.TextureBinding = TextureParameter->BindingIndex;
        Mapping.SamplerBinding = SamplerParameter->BindingIndex;

        auto LayoutIt = LayoutDescs.find(TextureParameter->RegisterSpace);
        if (LayoutIt != LayoutDescs.end())
            LayoutIt->second.CombinedSamplers.Add(Mapping);
    }

    for (auto& Entry : LayoutDescs)
    {
        FRHIResourceLayoutDesc& LayoutDesc = Entry.second;
        if (LayoutDesc.Bindings.IsEmpty())
            continue;

        TUniquePtr<IRHIResourceLayout> Layout = Device.CreateResourceLayout(LayoutDesc);
        if (!Layout.IsValid() || !Layout->IsValid())
        {
            TELOS_LOG(LogCore, Error,
                "[RenderCore] RHI rejected shader resource layout space={} '{}' "
                "({} descriptor bindings, {} named uniforms).",
                LayoutDesc.RegisterSpace,
                LayoutDesc.DebugName.IsEmpty() ? "<unnamed>" : LayoutDesc.DebugName.CStr(),
                LayoutDesc.Bindings.Num(),
                LayoutDesc.Uniforms.Num());
            return false;
        }
        ResourceLayouts.Add(TUniquePtr<IRHIResourceLayout>(Layout.Release()));
    }

    for (FUniformBuffer& Buffer : UniformBuffers)
    {
        FRHIBufferCreateDesc Desc;
        Desc.Size = Buffer.Size;
        Desc.Usage = ERHIBufferUsageFlags::Constant | ERHIBufferUsageFlags::TransferDestination;
        Desc.bHostVisible = true;
        Desc.DebugName = "ShaderConstants";

        // TArray intentionally exposes the engine container API rather than
        // std::vector::resize. Reserve once, then initialize every byte before
        // handing the upload memory to the backend.
        if (Buffer.Size == 0
            || Buffer.Size > static_cast<uint32_t>(TArray<uint8_t>::MaxSize))
        {
            return false;
        }

        TArray<uint8_t> Zeroes;
        Zeroes.Reserve(static_cast<int32_t>(Buffer.Size));
        for (uint32_t ByteIndex = 0; ByteIndex < Buffer.Size; ++ByteIndex)
            Zeroes.Add(0);

        // Graphics uniforms are backed by each render-pass frame slot's dynamic
        // upload arena. Compute programs retain their pass-local persistent UBOs.
        if (bCompute)
        {
            Buffer.Resource = Device.CreateBuffer(Desc, Zeroes.GetData());
            if (!Buffer.Resource.IsValid() || !Buffer.Resource->IsValid())
                return false;
        }
    }

    return true;
}

uint64_t FShaderProgram::GetResourceGeneration() const
{
    // Resource wrappers can be recreated in place while retaining their C++
    // address. Fold their backing-resource generations into the cache key so
    // a new view/buffer always produces a fresh immutable RHI binding set.
    uint64_t Result = ResourceGeneration ^ 1469598103934665603ull;
    const auto Mix = [&Result](uint64_t Value)
    {
        Result ^= Value;
        Result *= 1099511628211ull;
    };

    for (const FResourceBinding& Binding : ResourceBindings)
    {
        Mix(static_cast<uint64_t>(Binding.Type));
        if (Binding.Texture)
        {
            Mix(static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(Binding.Texture)));
            Mix(Binding.Texture->GetGeneration());
        }
        if (Binding.StorageBuffer)
        {
            Mix(static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(Binding.StorageBuffer)));
            Mix(Binding.StorageBuffer->GetGeneration());
        }
    }
    return Result;
}

void FShaderProgram::AdvanceResourceGeneration()
{
    ++ResourceGeneration;
    if (ResourceGeneration == 0)
        ++ResourceGeneration;
}

void FShaderProgram::Destroy()
{
    AdvanceResourceGeneration();
    ++ParameterVersion;
    if (ParameterVersion == 0)
        ++ParameterVersion;
    UniformBuffers.Empty();
    ResourceBindings.Empty();
    NamedUniforms.Empty();
    ParameterLookup.Empty();
    NamedUniformLookup.Empty();
    Parameters.Empty();
    VertexInputs.Empty();
    SourceDependencies.Empty();
    CombinedSamplers.Empty();
    VertexShader.Reset();
    FragmentShader.Reset();
    ComputeShader.Reset();
    ResourceLayouts.Empty();
    GraphicsPipeline.Reset();
    ComputePipeline.Reset();
    ThreadGroupSize[0] = ThreadGroupSize[1] = ThreadGroupSize[2] = 1;
    bCompute = false;
    bCachedValid = false;
}

bool FShaderProgram::ComputeIsValid() const
{
    const bool bHasShader = bCompute
        ? ComputeShader.IsValid()
        : VertexShader.IsValid() && FragmentShader.IsValid();
    if (!bHasShader)
        return false;

    for (const TUniquePtr<IRHIResourceLayout>& Layout : ResourceLayouts)
    {
        if (!Layout.IsValid() || !Layout->IsValid())
            return false;
    }
    return true;
}

void FShaderProgram::RebuildParameterLookup()
{
    ParameterLookup.Empty();
    if (Parameters.IsEmpty())
    {
        ParameterLookup.SetNum(8);
        return;
    }

    int32_t Capacity = 8;
    while (Capacity < Parameters.Num() * 2)
        Capacity <<= 1;
    ParameterLookup.SetNum(Capacity);
    const int32_t Mask = Capacity - 1;
    for (int32_t Index = 0; Index < Parameters.Num(); ++Index)
    {
        const char* Name = Parameters[Index].Name.CStr();
        if (!Name || !Name[0])
            continue;
        const uint32_t Hash = HashShaderName(Name);
        int32_t Slot = static_cast<int32_t>(Hash) & Mask;
        for (;;)
        {
            FNameLookupSlot& Entry = ParameterLookup[Slot];
            if (Entry.Index == 0)
            {
                Entry.Hash = Hash;
                Entry.Index = Index + 1;
                break;
            }
            if (Entry.Hash == Hash)
            {
                const FShaderProgramParameter& Existing =
                    Parameters[Entry.Index - 1];
                if (Existing.Name == Name)
                    break;
            }
            Slot = (Slot + 1) & Mask;
        }
    }
}

void FShaderProgram::RebuildNamedUniformLookup()
{
    NamedUniformLookup.Empty();
    if (NamedUniforms.IsEmpty())
    {
        NamedUniformLookup.SetNum(8);
        return;
    }

    int32_t Capacity = 8;
    while (Capacity < NamedUniforms.Num() * 2)
        Capacity <<= 1;
    NamedUniformLookup.SetNum(Capacity);
    const int32_t Mask = Capacity - 1;
    for (int32_t Index = 0; Index < NamedUniforms.Num(); ++Index)
    {
        const char* Name = NamedUniforms[Index].Name.CStr();
        if (!Name || !Name[0])
            continue;
        const uint32_t Hash = HashShaderName(Name);
        int32_t Slot = static_cast<int32_t>(Hash) & Mask;
        for (;;)
        {
            FNameLookupSlot& Entry = NamedUniformLookup[Slot];
            if (Entry.Index == 0)
            {
                Entry.Hash = Hash;
                Entry.Index = Index + 1;
                break;
            }
            if (Entry.Hash == Hash)
            {
                const FNamedUniform& Existing = NamedUniforms[Entry.Index - 1];
                if (Existing.Name == Name)
                    break;
            }
            Slot = (Slot + 1) & Mask;
        }
    }
}

const FShaderProgramParameter* FShaderProgram::FindParameter(const char* Name) const
{
    if (!Name || !Name[0])
        return nullptr;
    return FindParameter(Name, HashShaderName(Name));
}

const FShaderProgramParameter* FShaderProgram::FindParameter(
    const char* Name, uint32_t Hash) const
{
    if (!Name || !Name[0])
        return nullptr;
    if (ParameterLookup.IsEmpty())
    {
        for (const FShaderProgramParameter& Parameter : Parameters)
            if (Parameter.Name == Name)
                return &Parameter;
        return nullptr;
    }

    const int32_t Mask = ParameterLookup.Num() - 1;
    int32_t Slot = static_cast<int32_t>(Hash) & Mask;
    for (;;)
    {
        const FNameLookupSlot& Entry = ParameterLookup[Slot];
        if (Entry.Index == 0)
            return nullptr;
        if (Entry.Hash == Hash)
        {
            const FShaderProgramParameter& Parameter = Parameters[Entry.Index - 1];
            if (Parameter.Name == Name)
                return &Parameter;
        }
        Slot = (Slot + 1) & Mask;
    }
}

const FShaderProgramParameter* FShaderProgram::FindParameter(
    ERHIShaderStage Stage,
    const char* Name) const
{
    if (!Name || !Name[0])
        return nullptr;

    const uint8_t StageMask = RHIShaderStageBit(Stage);
    for (const FShaderProgramParameter& Parameter : Parameters)
    {
        if (Parameter.Name == Name
            && (Parameter.StageMask == 0 || (Parameter.StageMask & StageMask) != 0))
            return &Parameter;
    }
    return nullptr;
}

FShaderUniform* FShaderProgram::FindUniformBinding(const char* Name)
{
    if (!Name || !Name[0])
        return nullptr;
    if (NamedUniformLookup.IsEmpty())
    {
        for (FNamedUniform& Binding : NamedUniforms)
            if (Binding.Name == Name)
                return &Binding.Uniform;
        return nullptr;
    }

    const uint32_t Hash = HashShaderName(Name);
    const int32_t Mask = NamedUniformLookup.Num() - 1;
    int32_t Slot = static_cast<int32_t>(Hash) & Mask;
    for (;;)
    {
        const FNameLookupSlot& Entry = NamedUniformLookup[Slot];
        if (Entry.Index == 0)
            return nullptr;
        if (Entry.Hash == Hash)
        {
            FNamedUniform& Binding = NamedUniforms[Entry.Index - 1];
            if (Binding.Name == Name)
                return &Binding.Uniform;
        }
        Slot = (Slot + 1) & Mask;
    }
}

FShaderUniform* FShaderProgram::FindTextureBinding(const char* Name)
{
    if (!Name || !Name[0])
        return nullptr;

    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter)
        return nullptr;

    if (Parameter->Kind == ERenderShaderParameterKind::Sampler)
    {
        for (const FShaderProgramParameter& Candidate : Parameters)
        {
            if (Candidate.Kind == ERenderShaderParameterKind::Texture
                && Candidate.BindingSlot == Parameter->BindingSlot)
                return FindUniformBinding(Candidate.Name.CStr());
        }
    }

    return IsTextureParameter(Parameter->Kind) ? FindUniformBinding(Name) : nullptr;
}

bool FShaderProgram::GetUniformUploadSize(
    const char* Name, uint16_t Count, uint32_t& OutSize) const
{
    OutSize = 0;
    if (!Name || !Name[0] || Count == 0)
        return false;

    const FShaderProgramParameter* Parameter = FindParameter(Name);
    return Parameter && ComputeUniformUploadSize(*Parameter, Count, OutSize);
}

const FShaderProgramParameter* FShaderProgram::ResolveUniformUpload(
    const FShaderUniform& Uniform, uint16_t Count, uint32_t& OutSize) const
{
    OutSize = 0;
    if (!Uniform.IsValid() || Count == 0)
        return nullptr;
    if (Uniform.CachedProgram == this
        && Uniform.CachedParameter
        && Uniform.CachedParameterVersion == ParameterVersion)
    {
        return ComputeUniformUploadSize(*Uniform.CachedParameter, Count, OutSize)
            ? Uniform.CachedParameter : nullptr;
    }
    const char* Name = Uniform.GetDesc().Name.CStr();
    if (!Name || !Name[0])
        return nullptr;
    const FShaderProgramParameter* Parameter = FindParameter(Name, Uniform.GetNameHash());
    if (!Parameter || !ComputeUniformUploadSize(*Parameter, Count, OutSize))
        return nullptr;
    return Parameter;
}

bool FShaderProgram::SetUniformData(const char* Name, const void* Data, uint16_t Count)
{
    if (!Data || Count == 0)
        return false;

    const FShaderProgramParameter* Parameter = FindParameter(Name);
    uint32_t UploadSize = 0;
    if (!Parameter || !ComputeUniformUploadSize(*Parameter, Count, UploadSize))
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Cannot set uniform '{}': reflected parameter not found or not a usable uniform.",
            Name ? Name : "<null>");
        return false;
    }

    FUniformBuffer* Buffer = nullptr;
    for (FUniformBuffer& Candidate : UniformBuffers)
    {
        if (Candidate.RegisterSpace == Parameter->RegisterSpace
            && Candidate.Binding == Parameter->BindingIndex)
        {
            Buffer = &Candidate;
            break;
        }
    }
    if (!Buffer || !Buffer->Resource.IsValid())
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Cannot set uniform '{}': constant buffer resource is missing.",
            Name);
        return false;
    }

    const uint64_t Size = UploadSize;
    if (static_cast<uint64_t>(Parameter->Offset) + Size > Buffer->Size)
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Cannot set uniform '{}': offset={}, size={}, bufferSize={}.",
            Name, Parameter->Offset, Size, Buffer->Size);
        return false;
    }

    if (!Buffer->Resource->Update(Parameter->Offset, Data, Size))
    {
        TELOS_LOG(LogCore, Warning, "[RenderCore] Failed to upload uniform '{}'.", Name);
        return false;
    }
    return true;
}

bool FShaderProgram::SetUniformData(
    FRenderPass& Pass, const char* Name, const void* Data, uint16_t Count)
{
    if (!Data || Count == 0)
        return false;

    const FShaderProgramParameter* Parameter = FindParameter(Name);
    uint32_t UploadSize = 0;
    if (!Parameter || !ComputeUniformUploadSize(*Parameter, Count, UploadSize))
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Cannot set uniform '{}': reflected parameter not found or not a usable uniform.",
            Name ? Name : "<null>");
        return false;
    }

    int32_t BufferIndex = -1;
    for (int32_t CandidateIndex = 0; CandidateIndex < UniformBuffers.Num(); ++CandidateIndex)
    {
        const FUniformBuffer& Candidate = UniformBuffers[CandidateIndex];
        if (Candidate.RegisterSpace == Parameter->RegisterSpace
            && Candidate.Binding == Parameter->BindingIndex)
        {
            BufferIndex = CandidateIndex;
            break;
        }
    }
    if (BufferIndex < 0)
        return false;
    const FUniformBuffer& Buffer = UniformBuffers[BufferIndex];

    const uint64_t Size = UploadSize;
    if (static_cast<uint64_t>(Parameter->Offset) + Size > Buffer.Size)
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Cannot set uniform '{}': offset={}, size={}, bufferSize={}.",
            Name, Parameter->Offset, Size, Buffer.Size);
        return false;
    }

    if (!Pass.WriteUniformData(
            *this, BufferIndex, Parameter->Offset, Data, Size))
    {
        TELOS_LOG(LogCore, Warning, "[RenderCore] Failed to upload frame-scoped uniform '{}'.", Name);
        return false;
    }
    return true;
}

bool FShaderProgram::SetUniformDataResolved(
    FRenderPass& Pass,
    const FShaderProgramParameter& Parameter,
    const void* Data,
    uint32_t UploadSize)
{
    if (!Data || UploadSize == 0 || Parameter.UniformBufferIndex < 0
        || Parameter.UniformBufferIndex >= UniformBuffers.Num())
    {
        return false;
    }

    const FUniformBuffer& Buffer =
        UniformBuffers[Parameter.UniformBufferIndex];
    if (static_cast<uint64_t>(Parameter.Offset) + UploadSize > Buffer.Size)
        return false;

    return Pass.WriteUniformData(
        *this, Parameter.UniformBufferIndex,
        Parameter.Offset, Data, UploadSize);
}

bool FShaderProgram::SetTextureResource(const char* Name, FTexture& Texture)
{
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    return Parameter && SetTextureResource(*Parameter, Texture);
}

bool FShaderProgram::SetTextureResource(
    const FShaderProgramParameter& Parameter,
    FTexture& Texture)
{
    if (!Parameter.bUsed || !Texture.IsValid())
        return false;

    bool bBound = false;
    bool bChanged = false;
    if (IsTextureParameter(Parameter.Kind))
    {
        // A sampled texture and its sampler have different target binding
        // indices but share the same canonical register slot.
        for (FResourceBinding& Binding : ResourceBindings)
        {
            if (Binding.BindingSlot == Parameter.BindingSlot
                && (Binding.Type == ERHIResourceBindingType::SampledTexture
                    || Binding.Type == ERHIResourceBindingType::Sampler))
            {
                if (Binding.Texture != &Texture)
                {
                    Binding.Texture = &Texture;
                    bChanged = true;
                }
                bBound = true;
            }
        }
    }
    else if (Parameter.Kind == ERenderShaderParameterKind::StorageTexture)
    {
        for (FResourceBinding& Binding : ResourceBindings)
        {
            if (Binding.RegisterSpace == Parameter.RegisterSpace
                && Binding.Binding == Parameter.BindingIndex
                && Binding.Type == ERHIResourceBindingType::StorageTexture)
            {
                if (Binding.Texture != &Texture)
                {
                    Binding.Texture = &Texture;
                    bChanged = true;
                }
                bBound = true;
            }
        }
    }
    if (bChanged)
        AdvanceResourceGeneration();
    return bBound;
}

bool FShaderProgram::SetStorageBufferResource(const char* Name, FStorageBuffer& Buffer)
{
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (!Parameter || !Parameter->bUsed
        || Parameter->Kind != ERenderShaderParameterKind::StorageBuffer
        || !Buffer.IsValid())
        return false;

    for (FResourceBinding& Binding : ResourceBindings)
    {
        if (Binding.RegisterSpace == Parameter->RegisterSpace
            && Binding.Binding == Parameter->BindingIndex
            && Binding.Type == ERHIResourceBindingType::StorageBuffer)
        {
            if (Binding.StorageBuffer != &Buffer)
            {
                Binding.StorageBuffer = &Buffer;
                AdvanceResourceGeneration();
            }
            return true;
        }
    }
    return false;
}

TArray<TUniquePtr<IRHIBindingSet>> FShaderProgram::CreateBindingSets(
    IRHIDevice& Device,
    IRHIBuffer* DynamicUniformBuffer,
    const TArray<uint32_t>* DynamicUniformSizes)
{
    TArray<IRHIBuffer*> DynamicUniformBuffers;
    if (!bCompute && DynamicUniformBuffer)
    {
        DynamicUniformBuffers.SetNum(UniformBuffers.Num());
        for (int32_t Index = 0; Index < DynamicUniformBuffers.Num(); ++Index)
            DynamicUniformBuffers[Index] = DynamicUniformBuffer;
    }
    return CreateBindingSets(Device, DynamicUniformBuffers, DynamicUniformSizes);
}

TArray<TUniquePtr<IRHIBindingSet>> FShaderProgram::CreateBindingSets(
    IRHIDevice& Device,
    const TArray<IRHIBuffer*>& DynamicUniformBuffers,
    const TArray<uint32_t>* DynamicUniformSizes)
{
    TArray<TUniquePtr<IRHIBindingSet>> BindingSets;
    for (int32_t LayoutIndex = 0; LayoutIndex < ResourceLayouts.Num(); ++LayoutIndex)
    {
        IRHIResourceLayout* Layout = ResourceLayouts[LayoutIndex].Get();
        if (!Layout)
            return TArray<TUniquePtr<IRHIBindingSet>>();

        const FRHIResourceLayoutDesc& LayoutDesc = Layout->GetDesc();
        const uint32_t RegisterSpace = LayoutDesc.RegisterSpace;

        FRHIBindingSetDesc Desc;
        Desc.Layout = Layout;
        Desc.DebugName = "ShaderProgramBindings";

        for (int32_t BufferIndex = 0; BufferIndex < UniformBuffers.Num(); ++BufferIndex)
        {
            const FUniformBuffer& Buffer = UniformBuffers[BufferIndex];
            if (Buffer.RegisterSpace != RegisterSpace)
                continue;

            FRHIBindingResource Resource;
            Resource.RegisterSpace = RegisterSpace;
            Resource.Binding = Buffer.Binding;
            if (bCompute)
            {
                Resource.Buffer = Buffer.Resource.Get();
                Resource.BufferSize = Buffer.Size;
            }
            else
            {
                if (BufferIndex >= DynamicUniformBuffers.Num()
                    || !DynamicUniformBuffers[BufferIndex])
                {
                    return TArray<TUniquePtr<IRHIBindingSet>>();
                }

                uint64_t RequestedSize = Buffer.Size;
                if (DynamicUniformSizes
                    && BufferIndex < DynamicUniformSizes->Num()
                    && (*DynamicUniformSizes)[BufferIndex] != 0)
                {
                    RequestedSize = (*DynamicUniformSizes)[BufferIndex];
                }
                if (RequestedSize == 0 || RequestedSize > Buffer.Size)
                    return TArray<TUniquePtr<IRHIBindingSet>>();

                const uint64_t Alignment = std::max(
                    1u, Device.GetCapabilities().ConstantBufferOffsetAlignment);
                const uint64_t AlignedSize =
                    ((RequestedSize + Alignment - 1) / Alignment) * Alignment;
                Resource.Buffer = DynamicUniformBuffers[BufferIndex];
                Resource.BufferSize = AlignedSize;
            }
            Desc.Resources.Add(Resource);
        }

        for (const FResourceBinding& Binding : ResourceBindings)
        {
            if (Binding.RegisterSpace != RegisterSpace)
                continue;

            FRHIBindingResource Resource;
            Resource.RegisterSpace = RegisterSpace;
            Resource.Binding = Binding.Binding;
            if (Binding.Type == ERHIResourceBindingType::SampledTexture
                || Binding.Type == ERHIResourceBindingType::StorageTexture)
            {
                if (!Binding.Texture || !Binding.Texture->GetRHITextureView())
                    return TArray<TUniquePtr<IRHIBindingSet>>();
                Resource.Texture = Binding.Texture->GetRHITextureView();
            }
            else if (Binding.Type == ERHIResourceBindingType::Sampler)
            {
                if (!Binding.Texture || !Binding.Texture->GetRHISampler())
                    return TArray<TUniquePtr<IRHIBindingSet>>();
                Resource.Sampler = Binding.Texture->GetRHISampler();
            }
            else if (Binding.Type == ERHIResourceBindingType::StorageBuffer)
            {
                if (!Binding.StorageBuffer || !Binding.StorageBuffer->Resource.IsValid())
                    return TArray<TUniquePtr<IRHIBindingSet>>();
                Resource.Buffer = Binding.StorageBuffer->Resource.Get();
                Resource.BufferSize = Binding.StorageBuffer->Desc.Size;
            }
            Desc.Resources.Add(Resource);
        }

        TUniquePtr<IRHIBindingSet> BindingSet = Device.CreateBindingSet(Desc);
        if (!BindingSet.IsValid() || !BindingSet->IsValid())
            return TArray<TUniquePtr<IRHIBindingSet>>();
        BindingSets.Add(TUniquePtr<IRHIBindingSet>(BindingSet.Release()));
    }
    return BindingSets;
}
bool FShaderProgram::SetUniform(FRenderPass& Pass, const char* Name, const void* Data, uint16_t Count)
{
    return !bCompute && SetUniformData(Pass, Name, Data, Count);
}

bool FShaderProgram::BindTexture(FRenderPass& Pass, const char* Name, FTexture& Texture)
{
    const FShaderProgramParameter* Parameter = FindParameter(Name);
    if (bCompute || !Parameter || !SetTextureResource(*Parameter, Texture))
        return false;

    // Texture and sampler descriptors may have distinct RHI binding indices,
    // but they share the reflected canonical slot. Mark that slot directly
    // rather than relying on which side was first in ResourceBindings.
    Pass.MarkTextureBinding(*this, Parameter->BindingSlot);
    return true;
}

bool FShaderProgram::SetUniform(FComputePass&, const char* Name, const void* Data, uint16_t Count)
{
    return bCompute && SetUniformData(Name, Data, Count);
}

bool FShaderProgram::BindTexture(FComputePass&, const char* Name, FTexture& Texture)
{
    // The pass tracks explicit per-dispatch bindings and refreshes descriptor
    // sets only after every required resource has been rebound.
    return bCompute && SetTextureResource(Name, Texture);
}

FComputePass::~FComputePass()
{
    Destroy();
}

bool FComputePass::Create(FRenderDevice& InDevice, const char*)
{
    Destroy();
    RenderDevice = &InDevice;
    if (!InDevice.IsInitialized())
        return false;

    Device = InDevice.GetRHI();
    if (!Device) return false;
    QueueType = ERHICommandQueueType::Compute;
    Queue = Device->GetCommandQueue(QueueType);
    if (!Queue)
    {
        QueueType = ERHICommandQueueType::Graphics;
        Queue = Device->GetCommandQueue(QueueType);
    }
    if (!Queue)
    {
        Destroy();
        return false;
    }

    Allocator = Device->CreateCommandAllocator(QueueType);
    if (!Allocator.IsValid())
    {
        Destroy();
        return false;
    }

    CommandList = Device->CreateCommandList(QueueType, *Allocator);
    Fence = Device->CreateFence();
    if (!CommandList.IsValid() || !Fence.IsValid())
    {
        Destroy();
        return false;
    }
    return true;
}

void FComputePass::Destroy()
{
    if (bRecording && CommandList.IsValid())
    {
        CommandList->End();
        bRecording = false;
    }
    if (Fence.IsValid() && FenceValue)
    {
        if (!RHIIsSuccess(Fence->Wait(FenceValue, UINT64_MAX)) && Device)
            Device->WaitIdle();
    }
    ProgramBindingCaches.Empty();
    Pipeline.Reset();
    Program = nullptr;
    RetainedProgram.Reset();
    RetainedStorageBuffers.Empty();
    RetainedTextures.Empty();
    PendingQueueWaits.Empty();
    BoundTextureSlots.Empty();
    BoundStorageBindings.Empty();
    CommandList.Reset();
    Allocator.Reset();
    Fence.Reset();
    Device = nullptr;
    RenderDevice = nullptr;
    Queue = nullptr;
    QueueType = ERHICommandQueueType::Compute;
    FenceValue = 0;
    bRecording = false;
}

bool FComputePass::IsValid() const
{
    return Device && Queue && Allocator.IsValid() && CommandList.IsValid() && Fence.IsValid();
}

bool FComputePass::Begin()
{
    if (!IsValid())
        return false;
    if (FenceValue && !RHIIsSuccess(Fence->Wait(FenceValue, UINT64_MAX)))
        return false;
    if (!Allocator->Reset())
        return false;

    // The fence above ends the lifetime of every resource referenced by the
    // previous dispatches. Drop descriptor sets before releasing their owners.
    ProgramBindingCaches.Empty();
    Pipeline.Reset();
    Program = nullptr;
    RetainedProgram.Reset();
    RetainedStorageBuffers.Empty();
    RetainedTextures.Empty();
    PendingQueueWaits.Empty();
    BoundTextureSlots.Empty();
    BoundStorageBindings.Empty();
    if (!CommandList->Begin())
        return false;
    bRecording = true;
    return true;
}

bool FComputePass::BindProgram(FShaderProgram& InProgram)
{
    if (!bRecording || !IsValid() || !InProgram.IsCompute() || !InProgram.IsValid())
        return false;

    // One compute pipeline may be used repeatedly within a pass. Switching to a
    // different pipeline after recording dispatches would destroy an object that
    // the command list still references, so begin a new pass for another program.
    if (Program)
    {
        if (Program != &InProgram || !Pipeline.IsValid())
            return false;
        return CommandList->SetComputePipeline(*Pipeline)
            && (AreProgramResourcesBound() ? RefreshProgramBindings(InProgram) : true);
    }

    FRHIComputePipelineDesc Desc;
    Desc.ComputeShader = InProgram.ComputeShader.Get();
    for (const TUniquePtr<IRHIResourceLayout>& Layout : InProgram.ResourceLayouts)
        Desc.ResourceLayouts.Add(Layout.Get());
    Desc.DebugName = "RenderCoreComputePipeline";

    Pipeline = Device->CreateComputePipeline(Desc);
    if (!Pipeline.IsValid() || !Pipeline->IsValid()
        || !CommandList->SetComputePipeline(*Pipeline))
    {
        Pipeline.Reset();
        return false;
    }

    Program = &InProgram;
    BoundTextureSlots.Empty();
    BoundStorageBindings.Empty();
    return AreProgramResourcesBound() ? RefreshProgramBindings(InProgram) : true;
}

bool FComputePass::BindProgram(const TSharedPtr<FShaderProgram>& InProgram)
{
    if (!bRecording || !InProgram.IsValid() || (Program && Program != InProgram.Get()))
        return false;

    // Keep the program alive even if pipeline/binding setup reports failure
    // after storing its raw address in pass state. Do not replace the retained
    // owner when this pass already records commands for another program.
    RetainedProgram = InProgram;
    return BindProgram(*InProgram);
}

bool FComputePass::AreProgramResourcesBound() const
{
    if (!Program)
        return false;

    for (const FShaderProgram::FResourceBinding& Resource : Program->ResourceBindings)
    {
        if (Resource.Type == ERHIResourceBindingType::SampledTexture
            || Resource.Type == ERHIResourceBindingType::Sampler)
        {
            bool bBound = false;
            for (uint32_t Slot : BoundTextureSlots)
                if (Slot == Resource.BindingSlot)
                {
                    bBound = true;
                    break;
                }
            if (!bBound || !Resource.Texture)
                return false;
        }
        else if (Resource.Type == ERHIResourceBindingType::StorageTexture
            || Resource.Type == ERHIResourceBindingType::StorageBuffer)
        {
            const uint64_t Key =
                (static_cast<uint64_t>(Resource.RegisterSpace) << 32)
                | static_cast<uint64_t>(Resource.Binding);
            bool bBound = false;
            for (uint64_t BoundKey : BoundStorageBindings)
                if (BoundKey == Key)
                {
                    bBound = true;
                    break;
                }
            const bool bHasResource = Resource.Type == ERHIResourceBindingType::StorageTexture
                ? Resource.Texture != nullptr
                : Resource.StorageBuffer != nullptr;
            if (!bBound || !bHasResource)
                return false;
        }
    }
    return true;
}

void FComputePass::MarkTextureBinding(uint32_t BindingSlot)
{
    if (!BoundTextureSlots.Contains(BindingSlot))
        BoundTextureSlots.Add(BindingSlot);
}

void FComputePass::MarkStorageBinding(uint32_t RegisterSpace, uint32_t Binding)
{
    const uint64_t Key =
        (static_cast<uint64_t>(RegisterSpace) << 32)
        | static_cast<uint64_t>(Binding);
    if (!BoundStorageBindings.Contains(Key))
        BoundStorageBindings.Add(Key);
}

bool FComputePass::RefreshProgramBindings(FShaderProgram& InProgram)
{
    if (!IsValid() || Program != &InProgram || !AreProgramResourcesBound())
        return false;

    const uint64_t ResourceGeneration = InProgram.GetResourceGeneration();
    FProgramBindingCache* Cache = nullptr;
    for (FProgramBindingCache& Candidate : ProgramBindingCaches)
    {
        if (Candidate.Program == &InProgram
            && Candidate.ResourceGeneration == ResourceGeneration)
        {
            Cache = &Candidate;
            break;
        }
    }

    if (!Cache)
    {
        const int32_t CacheIndex = ProgramBindingCaches.Num();
        FProgramBindingCache& NewCache = ProgramBindingCaches.Emplace();
        NewCache.Program = &InProgram;
        NewCache.ResourceGeneration = ResourceGeneration;
        NewCache.BindingSets = InProgram.CreateBindingSets(*Device);
        if (NewCache.BindingSets.Num() != InProgram.ResourceLayouts.Num())
        {
            ProgramBindingCaches.RemoveAt(CacheIndex);
            return false;
        }
        Cache = &NewCache;
    }

    for (uint32_t LayoutIndex = 0; LayoutIndex < static_cast<uint32_t>(Cache->BindingSets.Num()); ++LayoutIndex)
    {
        TUniquePtr<IRHIBindingSet>& BindingSet = Cache->BindingSets[static_cast<int32_t>(LayoutIndex)];
        if (!BindingSet.IsValid() || !BindingSet->GetDesc().Layout)
            return false;
        const uint32_t RegisterSpace =
            BindingSet->GetDesc().Layout->GetDesc().RegisterSpace;
        if (!CommandList->SetBindingSet(RegisterSpace, *BindingSet))
        {
            return false;
        }
    }
    return true;
}

bool FComputePass::BindStorageBuffer(
    uint32_t RegisterSpace,
    uint32_t Binding,
    FStorageBuffer& Buffer,
    ERHIAccess Access)
{
    if (!bRecording || !Program || !Buffer.IsValid())
        return false;

    const ERHIResourceState RequiredState = Access == ERHIAccess::Read
        ? ERHIResourceState::ShaderResource
        : ERHIResourceState::UnorderedAccess;
    if (Buffer.CurrentState != RequiredState)
    {
        FRHIResourceBarrierDesc Barrier;
        Barrier.Resource = Buffer.Resource.Get();
        Barrier.Before = Buffer.CurrentState;
        Barrier.After = RequiredState;
        if (!CommandList->ResourceBarrier(&Barrier, 1))
            return false;
        Buffer.CurrentState = RequiredState;
    }

    for (const FShaderProgramParameter& Parameter : Program->Parameters)
    {
        if (Parameter.Kind == ERenderShaderParameterKind::StorageBuffer
            && Parameter.RegisterSpace == RegisterSpace
            && Parameter.BindingIndex == Binding)
        {
            if (!Program->SetStorageBufferResource(Parameter.Name.CStr(), Buffer))
                return false;
            MarkStorageBinding(RegisterSpace, Binding);
            return AreProgramResourcesBound() ? RefreshProgramBindings(*Program) : true;
        }
    }
    return false;
}

bool FComputePass::BindStorageBuffer(
    uint32_t RegisterSpace,
    uint32_t Binding,
    const TSharedPtr<FStorageBuffer>& Buffer,
    ERHIAccess Access)
{
    if (!Buffer.IsValid())
        return false;

    bool bAlreadyRetained = false;
    for (const TSharedPtr<FStorageBuffer>& Retained : RetainedStorageBuffers)
        if (Retained.Get() == Buffer.Get())
        {
            bAlreadyRetained = true;
            break;
        }
    if (!bAlreadyRetained)
        RetainedStorageBuffers.Add(Buffer);

    // Retain before the reference overload can publish the borrowed pointer into
    // the program's binding table, including on a failed binding-set refresh.
    return BindStorageBuffer(RegisterSpace, Binding, *Buffer, Access);
}

bool FComputePass::BindStorageTexture(
    uint32_t RegisterSpace,
    uint32_t Binding,
    FTexture& Texture,
    ERHIAccess)
{
    if (!bRecording || !Program || !Texture.IsValid())
        return false;

    for (const FShaderProgramParameter& Parameter : Program->Parameters)
    {
        if (Parameter.Kind == ERenderShaderParameterKind::StorageTexture
            && Parameter.RegisterSpace == RegisterSpace
            && Parameter.BindingIndex == Binding)
        {
            if (!Program->SetTextureResource(Parameter.Name.CStr(), Texture))
                return false;
            MarkStorageBinding(RegisterSpace, Binding);
            return AreProgramResourcesBound() ? RefreshProgramBindings(*Program) : true;
        }
    }
    return false;
}

bool FComputePass::BindStorageTexture(
    uint32_t RegisterSpace,
    uint32_t Binding,
    const TSharedPtr<FTexture>& Texture,
    ERHIAccess Access)
{
    if (!Texture.IsValid())
        return false;

    bool bAlreadyRetained = false;
    for (const TSharedPtr<FTexture>& Retained : RetainedTextures)
        if (Retained.Get() == Texture.Get())
        {
            bAlreadyRetained = true;
            break;
        }
    if (!bAlreadyRetained)
        RetainedTextures.Add(Texture);

    return BindStorageTexture(RegisterSpace, Binding, *Texture, Access);
}

bool FComputePass::SetUniform(const FShaderUniform& Uniform, const void* Data, uint16_t Count)
{
    return bRecording && Program && Uniform.IsValid()
        && Program->SetUniform(*this, Uniform.GetDesc().Name.CStr(), Data, Count);
}

bool FComputePass::BindTexture(uint8_t, const FShaderUniform& Sampler, FTexture& Texture)
{
    if (!bRecording || !Program || !Sampler.IsValid()
        || !Program->BindTexture(*this, Sampler.GetDesc().Name.CStr(), Texture))
        return false;

    const FShaderProgramParameter* Parameter = Program->FindParameter(Sampler.GetDesc().Name.CStr());
    if (!Parameter)
        return false;
    MarkTextureBinding(Parameter->BindingSlot);
    return AreProgramResourcesBound() ? RefreshProgramBindings(*Program) : true;
}

bool FComputePass::BindTexture(
    uint8_t Stage,
    const FShaderUniform& Sampler,
    const TSharedPtr<FTexture>& Texture)
{
    if (!Texture.IsValid())
        return false;

    bool bAlreadyRetained = false;
    for (const TSharedPtr<FTexture>& Retained : RetainedTextures)
        if (Retained.Get() == Texture.Get())
        {
            bAlreadyRetained = true;
            break;
        }
    if (!bAlreadyRetained)
        RetainedTextures.Add(Texture);

    return BindTexture(Stage, Sampler, *Texture);
}

bool FComputePass::Dispatch(uint32_t GroupCountX, uint32_t GroupCountY, uint32_t GroupCountZ)
{
    return bRecording && IsValid() && Program && Pipeline.IsValid()
        && AreProgramResourcesBound()
        && RefreshProgramBindings(*Program)
        && CommandList->Dispatch(GroupCountX, GroupCountY, GroupCountZ);
}

bool FComputePass::WaitForRenderPass(const FRenderPass& RenderPass)
{
    if (!bRecording || !IsValid() || RenderPass.bRecording || RenderPass.bHasActiveFrame
        || RenderPass.Device != Device
        || RenderPass.ActiveFrameIndex >= static_cast<uint32_t>(RenderPass.FrameResources.Num()))
    {
        return false;
    }

    const FRenderPass::FFrameResources& Frame =
        RenderPass.FrameResources[static_cast<int32_t>(RenderPass.ActiveFrameIndex)];
    if (!Frame.Fence.IsValid() || Frame.FenceValue == 0)
        return false;

    // Same-queue submissions are already ordered by the queue; avoid a
    // redundant timeline wait that could be unsupported by older backends.
    if (RenderPass.Queue == Queue)
        return true;

    for (FRHIQueueFencePoint& Existing : PendingQueueWaits)
    {
        if (Existing.Fence != Frame.Fence.Get())
            continue;
        Existing.Value = std::max(Existing.Value, Frame.FenceValue);
        return true;
    }

    FRHIQueueFencePoint Wait;
    Wait.Fence = Frame.Fence.Get();
    Wait.Value = Frame.FenceValue;
    PendingQueueWaits.Add(Wait);
    return true;
}

bool FComputePass::WaitForGraphicsRetirement()
{
    return RenderDevice
        && WaitForGraphicsRetirement(RenderDevice->GetCommittedGraphicsRetirementValue());
}

bool FComputePass::WaitForGraphicsRetirement(uint64_t ThroughValue)
{
    if (!bRecording || !IsValid() || !RenderDevice)
        return false;
    if (ThroughValue == 0)
        return true;

    IRHIFence* RetirementFence = RenderDevice->GetGraphicsRetirementFence();
    if (!RetirementFence)
        return false;

    if (Queue == Device->GetCommandQueue(ERHICommandQueueType::Graphics))
        return true;

    for (FRHIQueueFencePoint& Existing : PendingQueueWaits)
    {
        if (Existing.Fence != RetirementFence)
            continue;
        Existing.Value = std::max(Existing.Value, ThroughValue);
        return true;
    }

    FRHIQueueFencePoint Wait;
    Wait.Fence = RetirementFence;
    Wait.Value = ThroughValue;
    PendingQueueWaits.Add(Wait);
    return true;
}

bool FComputePass::IsAsyncQueue() const
{
    return Queue && Device
        && Queue != Device->GetCommandQueue(ERHICommandQueueType::Graphics);
}

bool FComputePass::PrepareResourceBarriers(
    const TArray<FRHIResourceBarrierDesc>& Barriers)
{
    if (!bRecording || !CommandList.IsValid())
        return false;

    for (int32_t Index = 0; Index < Barriers.Num(); ++Index)
    {
        const FRHIResourceBarrierDesc& Barrier = Barriers[Index];
        if (!Barrier.Resource || !Barrier.Resource->IsValid()
            || Barrier.After == ERHIResourceState::Undefined)
            return false;
        for (int32_t Previous = 0; Previous < Index; ++Previous)
            if (Barriers[Previous].Resource == Barrier.Resource)
                return false;
    }

    return Barriers.IsEmpty()
        || CommandList->ResourceBarrier(Barriers.GetData(),
            static_cast<uint32_t>(Barriers.Num()));
}

bool FComputePass::Abort()
{
    if (!bRecording || !CommandList.IsValid())
        return false;
    const bool bEnded = CommandList->End();
    bRecording = false;
    PendingQueueWaits.Empty();
    return bEnded;
}

bool FComputePass::End()
{
    if (!bRecording || !IsValid())
        return false;

    const bool bCommandListEnded = CommandList->End();
    bRecording = false;
    if (!bCommandListEnded)
    {
        PendingQueueWaits.Empty();
        return false;
    }

    FRHIQueueSubmitDesc Desc;
    Desc.CommandLists.Add(CommandList.Get());
    for (const FRHIQueueFencePoint& Wait : PendingQueueWaits)
    {
        if (!Wait.Fence || Wait.Value == 0)
        {
            PendingQueueWaits.Empty();
            return false;
        }
        Desc.Waits.Add(Wait);
    }
    FRHIQueueFencePoint Signal;
    Signal.Fence = Fence.Get();
    Signal.Value = FenceValue + 1;
    Desc.Signals.Add(Signal);
    if (!RenderDevice || !RenderDevice->ExecuteRHICommand(
        [SubmitQueue = Queue, SubmitDesc = Desc]() mutable
        {
            return RHIIsSuccess(SubmitQueue->Submit(SubmitDesc));
        }))
    {
        PendingQueueWaits.Empty();
        return false;
    }

    FenceValue = Signal.Value;
    PendingQueueWaits.Empty();
    return true;
}
