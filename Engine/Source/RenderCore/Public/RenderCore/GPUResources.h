#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/RenderDevice.h"
#include "RenderCore/RenderState.h"
#include "RHI/RHIDevice.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Templates/SmartPointer.h"

class FRenderPass;
class FComputePass;
class FTexture;
class FShaderProgram;

enum class ERenderShaderParameterKind : uint8_t { Uniform, UniformBuffer, Texture, Sampler, StorageTexture, StorageBuffer };
enum class ERenderShaderParameterValueType : uint8_t { Scalar, Vector, Matrix, Texture, Sampler, Storage, Unknown };
enum class ERenderShaderScalarType : uint8_t { Unknown, Bool, Int, UInt, Float, Double };
enum class ERenderShaderParameterAccess : uint8_t { None, ReadOnly, WriteOnly, ReadWrite };
enum class ERenderShaderResourceDimension : uint8_t
{
    Unknown, Texture1D, Texture2D, Texture2DArray, Texture2DMS, Texture2DMSArray,
    Texture3D, TextureCube, TextureCubeArray, TypedBuffer, StructuredBuffer, ByteAddressBuffer
};

struct FShaderProgramParameter
{
    FString Name;
    // Containing cbuffer name; ViewParameters is updated once per view.
    FString BufferName;
    FString TypeName;
    ERenderShaderParameterKind Kind = ERenderShaderParameterKind::Uniform;
    ERenderShaderParameterValueType ValueType = ERenderShaderParameterValueType::Unknown;
    ERenderShaderScalarType ScalarType = ERenderShaderScalarType::Unknown;
    uint8_t ComponentCount = 1;
    uint8_t RowCount = 1;
    uint8_t ColumnCount = 1;
    uint16_t ArrayCount = 1;
    uint32_t Offset = 0;
    uint32_t Size = 0;
    // Descriptor register space / descriptor set and binding index within it.
    uint32_t RegisterSpace = 0;
    uint32_t BindingIndex = 0;
    uint32_t BindingSlot = 0;
    ERenderShaderParameterAccess Access = ERenderShaderParameterAccess::None;
    ERenderShaderResourceDimension Dimension = ERenderShaderResourceDimension::Unknown;
    uint32_t ElementStride = 0;
    uint8_t StageMask = 0;
    bool bUsed = false;
    // Filled in by FShaderProgram::CreateBindings; index into UniformBuffers.
    int32_t UniformBufferIndex = -1;
};

// Desktop GLSL combines separately declared Slang texture and sampler
// parameters into one sampler uniform. Keep the source-to-generated-name map
// with the program so the backend can bind the logical pair correctly.
struct FShaderCombinedSampler
{
    FString TextureName;
    FString SamplerName;
    FString CombinedName;
};

// Reflected vertex shader input location for one vertex layout element.
// Slang assigns SPIR-V/GLSL locations independently of D3D register semantics.
struct FShaderVertexInput
{
    ERenderVertexElement Element = ERenderVertexElement::Position;
    uint32_t Location = 0;
};

struct FShaderUniformDesc
{
    FString Name;
    uint16_t Count = 1;
    bool IsValid() const { return !Name.IsEmpty() && Count > 0; }
};

// Per-device GPU-local geometry heaps. Individual vertex/index buffers are
// lightweight range owners; their ranges return to the pool when the final
// shared owner (including any in-flight frame retention) is released.
class RenderCore_API FGeometryBufferPool
{
public:
    FGeometryBufferPool();
    ~FGeometryBufferPool();

private:
    friend class FRenderDevice;
    friend class FVertexBuffer;
    friend class FIndexBuffer;

    struct FAllocation
    {
        uint32_t PageIndex = 0xffffffffu;
        uint64_t Offset = 0;
        uint64_t Size = 0;

        bool IsValid() const
        {
            return PageIndex != 0xffffffffu && Size != 0;
        }
    };

    struct FImplementation;
    bool Initialize(FRenderDevice& Device);
    bool Allocate(
        bool bVertexBuffer,
        uint64_t Size,
        uint64_t Alignment,
        const void* InitialData,
        ERHIResourceState FinalState,
        FAllocation& OutAllocation);
    void Release(bool bVertexBuffer, const FAllocation& Allocation);
    IRHIBuffer* GetBuffer(bool bVertexBuffer, const FAllocation& Allocation) const;
    void Shutdown();
    bool AllocateVertex(
        const FRenderVertexBufferDesc& Desc, const void* InitialData, FAllocation& OutAllocation);
    bool AllocateIndex(
        const FRenderIndexBufferDesc& Desc, const void* InitialData, FAllocation& OutAllocation);
    void ReleaseVertex(const FAllocation& Allocation);
    void ReleaseIndex(const FAllocation& Allocation);
    IRHIBuffer* GetVertexBuffer(const FAllocation& Allocation) const;
    IRHIBuffer* GetIndexBuffer(const FAllocation& Allocation) const;

    TUniquePtr<FImplementation> Implementation;
};

class RenderCore_API FVertexBuffer
{
public:
    FVertexBuffer() = default;
    ~FVertexBuffer();
    FVertexBuffer(const FVertexBuffer&) = delete;
    FVertexBuffer& operator=(const FVertexBuffer&) = delete;
    FVertexBuffer(FVertexBuffer&& Other) noexcept;
    FVertexBuffer& operator=(FVertexBuffer&& Other) noexcept;

    bool Create(FRenderDevice& Device, const FRenderVertexBufferDesc& Desc, const void* InitialData);
    void Destroy();
    bool IsValid() const;
    uint64_t GetGeneration() const { return Generation; }
    const FRenderVertexBufferDesc& GetDesc() const { return Desc; }
    FRHIBufferView GetView() const;
private:
    friend class FRenderPass;
    FRenderVertexBufferDesc Desc;
    TSharedPtr<FGeometryBufferPool> Pool;
    FGeometryBufferPool::FAllocation Allocation;
    uint64_t Generation = 1;
    bool bValid = false;
};

class RenderCore_API FIndexBuffer
{
public:
    FIndexBuffer() = default;
    ~FIndexBuffer();
    FIndexBuffer(const FIndexBuffer&) = delete;
    FIndexBuffer& operator=(const FIndexBuffer&) = delete;
    FIndexBuffer(FIndexBuffer&& Other) noexcept;
    FIndexBuffer& operator=(FIndexBuffer&& Other) noexcept;

    bool Create(FRenderDevice& Device, const FRenderIndexBufferDesc& Desc, const void* InitialData);
    void Destroy();
    bool IsValid() const;
    uint64_t GetGeneration() const { return Generation; }
    const FRenderIndexBufferDesc& GetDesc() const { return Desc; }
    FRHIBufferView GetView() const;
private:
    friend class FRenderPass;
    FRenderIndexBufferDesc Desc;
    TSharedPtr<FGeometryBufferPool> Pool;
    FGeometryBufferPool::FAllocation Allocation;
    uint64_t Generation = 1;
    bool bValid = false;
};

class RenderCore_API FStorageBuffer
{
public:
    bool Create(FRenderDevice& Device, const FRHIStorageBufferDesc& Desc, const void* InitialData = nullptr);
    void Destroy();
    bool IsValid() const;
    uint64_t GetGeneration() const { return Generation; }
    const FRHIStorageBufferDesc& GetDesc() const { return Desc; }
    bool Update(uint32_t Offset, const void* Data, uint32_t Size);
    bool Readback(uint32_t Offset, void* Data, uint32_t Size);
private:
    friend class FComputePass;
    friend class FRenderPass;
    friend class FShaderProgram;
    FRHIStorageBufferDesc Desc;
    TUniquePtr<IRHIBuffer> Resource;
    FRenderDevice* OwnerDevice = nullptr;
    ERHIResourceState CurrentState = ERHIResourceState::Common;
    uint64_t Generation = 1;
};

class RenderCore_API FShaderUniform
{
public:
    bool Create(const FShaderUniformDesc& Desc);
    void Destroy();
    bool IsValid() const { return bValid; }
    const FShaderUniformDesc& GetDesc() const { return Desc; }
    uint32_t GetNameHash() const { return NameHash; }
private:
    friend class FRenderPass;
    friend class FComputePass;
    friend class FShaderProgram;
    FShaderUniformDesc Desc;
    uint32_t NameHash = 0;
    bool bValid = false;
    // Cached reflection result when this handle was created by the program
    // currently validating it. Copies (for example scene primitives) inherit
    // the cache; the owner/version check makes stale entries fall back to the
    // hash lookup instead of dereferencing a destroyed parameter array.
    const FShaderProgram* CachedProgram = nullptr;
    const FShaderProgramParameter* CachedParameter = nullptr;
    uint64_t CachedParameterVersion = 0;
};

class RenderCore_API FShaderProgram
{
public:
    bool Create(FRenderDevice& Device, const FRHIShaderModuleDesc& VertexShader,
        const FRHIShaderModuleDesc& FragmentShader,
        const TArray<FShaderProgramParameter>& Parameters = TArray<FShaderProgramParameter>(),
        const TArray<FShaderVertexInput>& VertexInputs = TArray<FShaderVertexInput>(),
        const TArray<FShaderCombinedSampler>& CombinedSamplers = TArray<FShaderCombinedSampler>());
    bool Create(FRenderDevice& Device, const FRHIShaderModuleDesc& ComputeShader,
        const uint32_t ThreadGroupSize[3],
        const TArray<FShaderProgramParameter>& Parameters = TArray<FShaderProgramParameter>(),
        const TArray<FShaderCombinedSampler>& CombinedSamplers = TArray<FShaderCombinedSampler>());
    void Destroy();
    bool IsValid() const { return bCachedValid && ComputeIsValid(); }
    bool IsCompute() const { return bCompute; }
    uint64_t GetResourceGeneration() const;
    uint64_t GetParameterVersion() const { return ParameterVersion; }
    const uint32_t* GetThreadGroupSize() const { return ThreadGroupSize; }
    const TArray<FShaderProgramParameter>& GetParameters() const { return Parameters; }
    int32_t GetUniformBufferCount() const { return UniformBuffers.Num(); }
    const TArray<FShaderVertexInput>& GetVertexInputs() const { return VertexInputs; }
    const TArray<FString>& GetSourceDependencies() const { return SourceDependencies; }
    void SetSourceDependencies(const TArray<FString>& InDependencies) { SourceDependencies = InDependencies; }
    const TArray<FShaderCombinedSampler>& GetCombinedSamplers() const { return CombinedSamplers; }
    const FShaderVertexInput* FindVertexInput(ERenderVertexElement Element) const;
    const FShaderProgramParameter* FindParameter(const char* Name) const;
    const FShaderProgramParameter* FindParameter(const char* Name, uint32_t NameHash) const;
    const FShaderProgramParameter* FindParameter(ERHIShaderStage Stage, const char* Name) const;

    // Returns the exact byte count SetUniformData will consume for this reflected uniform and array count.
    bool GetUniformUploadSize(const char* Name, uint16_t Count, uint32_t& OutSize) const;
    // Resolves a reflected uniform and validates its upload size using a
    // precomputed name hash carried by FShaderUniform.
    const FShaderProgramParameter* ResolveUniformUpload(
        const FShaderUniform& Uniform, uint16_t Count, uint32_t& OutSize) const;

    FShaderUniform* FindUniformBinding(const char* Name);
    FShaderUniform* FindTextureBinding(const char* Name);

private:
    friend class FRenderPass;
    friend class FComputePass;
    struct FUniformBuffer
    {
        uint32_t RegisterSpace = 0;
        uint32_t Binding = 0;
        uint32_t Size = 0;
        FString BufferName;
        bool bPerView = false;
        TUniquePtr<IRHIBuffer> Resource;
    };
    struct FResourceBinding
    {
        FString Name;
        ERHIResourceBindingType Type = ERHIResourceBindingType::ConstantBuffer;
        uint32_t RegisterSpace = 0;
        uint32_t Binding = 0;
        uint32_t BindingSlot = 0;
        FTexture* Texture = nullptr;
        FStorageBuffer* StorageBuffer = nullptr;
    };
    struct FNamedUniform
    {
        FString Name;
        FShaderUniform Uniform;
        uint32_t RegisterSpace = 0;
        uint32_t Binding = 0;
        uint32_t Offset = 0;
        uint32_t Size = 0;
    };

    bool SetUniform(FRenderPass& Pass, const char* Name, const void* Data, uint16_t Count);
    bool BindTexture(FRenderPass& Pass, const char* Name, FTexture& Texture);
    bool SetUniform(FComputePass& Pass, const char* Name, const void* Data, uint16_t Count);
    bool BindTexture(FComputePass& Pass, const char* Name, FTexture& Texture);
    bool CreateBindings(IRHIDevice& Device, const TArray<FShaderProgramParameter>& InParameters);
    bool ComputeIsValid() const;
    void RebuildParameterLookup();
    void RebuildNamedUniformLookup();
    void AdvanceResourceGeneration();
    bool SetUniformData(const char* Name, const void* Data, uint16_t Count);
    bool SetUniformData(FRenderPass& Pass, const char* Name, const void* Data, uint16_t Count);
    bool SetUniformDataResolved(FRenderPass& Pass, const FShaderProgramParameter& Parameter,
        const void* Data, uint32_t UploadSize);
    bool SetTextureResource(const char* Name, FTexture& Texture);
    bool SetTextureResource(const FShaderProgramParameter& Parameter, FTexture& Texture);
    bool SetStorageBufferResource(const char* Name, FStorageBuffer& Buffer);
    TArray<TUniquePtr<IRHIBindingSet>> CreateBindingSets(
        IRHIDevice& Device, IRHIBuffer* DynamicUniformBuffer = nullptr,
        const TArray<uint32_t>* DynamicUniformSizes = nullptr);
    TArray<TUniquePtr<IRHIBindingSet>> CreateBindingSets(
        IRHIDevice& Device, const TArray<IRHIBuffer*>& DynamicUniformBuffers,
        const TArray<uint32_t>* DynamicUniformSizes = nullptr);

    struct FNameLookupSlot
    {
        uint32_t Hash = 0;
        // Stored as array index + 1 so zero can mark an empty slot.
        int32_t Index = 0;
    };

    uint64_t ResourceGeneration = 1;
    uint64_t ParameterVersion = 1;
    TArray<FUniformBuffer> UniformBuffers;
    TArray<FResourceBinding> ResourceBindings;
    TArray<FNamedUniform> NamedUniforms;
    TArray<FNameLookupSlot> ParameterLookup;
    TArray<FNameLookupSlot> NamedUniformLookup;
    TArray<FShaderProgramParameter> Parameters;
    TArray<FShaderVertexInput> VertexInputs;
    TArray<FString> SourceDependencies;
    TArray<FShaderCombinedSampler> CombinedSamplers;
    TUniquePtr<IRHIShaderModule> VertexShader;
    TUniquePtr<IRHIShaderModule> FragmentShader;
    TUniquePtr<IRHIShaderModule> ComputeShader;
    TArray<TUniquePtr<IRHIResourceLayout>> ResourceLayouts;
    TUniquePtr<IRHIGraphicsPipeline> GraphicsPipeline;
    TUniquePtr<IRHIComputePipeline> ComputePipeline;
    uint32_t ThreadGroupSize[3] = { 1, 1, 1 };
    bool bCompute = false;
    bool bCachedValid = false;
};

class RenderCore_API FComputePass
{
public:
    FComputePass() = default;
    ~FComputePass();
    FComputePass(const FComputePass&) = delete;
    FComputePass& operator=(const FComputePass&) = delete;
    bool Create(FRenderDevice& Device, const char* DebugName = nullptr);
    void Destroy();
    bool IsValid() const;
    bool Begin();

    // Reference overloads borrow resources through the submission fence.
    // Shared overloads retain every bound owner until that fence completes.
    bool BindProgram(FShaderProgram& Program);
    bool BindProgram(const TSharedPtr<FShaderProgram>& Program);
    bool BindStorageBuffer(uint32_t RegisterSpace, uint32_t Binding, FStorageBuffer& Buffer, ERHIAccess Access = ERHIAccess::ReadWrite);
    bool BindStorageBuffer(uint32_t RegisterSpace, uint32_t Binding, const TSharedPtr<FStorageBuffer>& Buffer, ERHIAccess Access = ERHIAccess::ReadWrite);
    bool BindStorageTexture(uint32_t RegisterSpace, uint32_t Binding, FTexture& Texture, ERHIAccess Access = ERHIAccess::ReadWrite);
    bool BindStorageTexture(uint32_t RegisterSpace, uint32_t Binding, const TSharedPtr<FTexture>& Texture, ERHIAccess Access = ERHIAccess::ReadWrite);
    bool SetUniform(const FShaderUniform& Uniform, const void* Data, uint16_t Count = 1);
    bool BindTexture(uint8_t Stage, const FShaderUniform& Sampler, FTexture& Texture);
    bool BindTexture(uint8_t Stage, const FShaderUniform& Sampler, const TSharedPtr<FTexture>& Texture);
    bool Dispatch(uint32_t GroupCountX, uint32_t GroupCountY = 1, uint32_t GroupCountZ = 1);
    bool PrepareResourceBarriers(const TArray<FRHIResourceBarrierDesc>& Barriers);
    // Abandons a command list that has not been submitted.
    bool Abort();
    bool IsRecording() const { return bRecording; }
    bool IsAsyncQueue() const;
    // Make this compute submission wait for a previously submitted graphics pass.
    // Useful when reusing an indirect-argument buffer that graphics just consumed.
    bool WaitForRenderPass(const FRenderPass& RenderPass);
    // Wait on the device graphics-retirement timeline before rewriting resources
    // that the previous graphics submission may still be reading.
    bool WaitForGraphicsRetirement();
    bool WaitForGraphicsRetirement(uint64_t ThroughValue);
    bool End();
    bool RefreshProgramBindings(FShaderProgram& Program);
private:
    friend class FRenderPass;
    FRenderDevice* RenderDevice = nullptr;
    IRHIDevice* Device = nullptr;
    IRHICommandQueue* Queue = nullptr;
    ERHICommandQueueType QueueType = ERHICommandQueueType::Compute;
    TUniquePtr<IRHICommandAllocator> Allocator;
    TUniquePtr<IRHICommandList> CommandList;
    TUniquePtr<IRHIFence> Fence;
    TUniquePtr<IRHIComputePipeline> Pipeline;
    struct FProgramBindingCache
    {
        const FShaderProgram* Program = nullptr;
        uint64_t ResourceGeneration = 0;
        TArray<TUniquePtr<IRHIBindingSet>> BindingSets;
    };
    TArray<FProgramBindingCache> ProgramBindingCaches;
    FShaderProgram* Program = nullptr;
    TSharedPtr<FShaderProgram> RetainedProgram;
    TArray<TSharedPtr<FStorageBuffer>> RetainedStorageBuffers;
    TArray<TSharedPtr<FTexture>> RetainedTextures;
    TArray<FRHIQueueFencePoint> PendingQueueWaits;
    TArray<uint32_t> BoundTextureSlots;
    // Encoded (RegisterSpace << 32) | Binding keys for storage resources.
    TArray<uint64_t> BoundStorageBindings;
    bool bRecording = false;

    bool AreProgramResourcesBound() const;
    void MarkTextureBinding(uint32_t BindingSlot);
    void MarkStorageBinding(uint32_t RegisterSpace, uint32_t Binding);
    uint64_t FenceValue = 0;
};
