#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/DrawPacket.h"
#include "Containers/Array.h"
#include "Containers/String.h"

class FRenderPass;

// Explicit policy describing which packets in a draw list may be reordered by
// render state. With no predicate every packet is emitted in submission order,
// which is the safe default for UI/compositing and other order-dependent draws.
// A drawing layer that owns depth-tested opaque geometry can opt in by supplying
// a predicate that classifies only packets where state sorting preserves image
// correctness.
enum class EDrawSortPhaseOrder : uint8_t
{
    // Reorder only contiguous runs of reorderable packets; ordered packets are barriers.
    PreserveOrderedPositions,
    // Emit every reorderable packet first, followed by ordered packets in submission order.
    ReorderableBeforeOrdered
};

struct FDrawSortPolicy
{
    using FReorderablePredicate = bool (*)(const FDrawPacket& Packet, const void* UserData);

    FReorderablePredicate IsReorderable = nullptr;
    const void* UserData = nullptr;
    EDrawSortPhaseOrder PhaseOrder = EDrawSortPhaseOrder::PreserveOrderedPositions;
};

struct FDrawPacketStateView
{
    const FShaderProgram* Program = nullptr;
    const FRenderPipelineState* PipelineState = nullptr;
    const FVertexBuffer* VertexBuffer = nullptr;
    const FIndexBuffer* IndexBuffer = nullptr;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
    int32_t VertexOffset = 0;
    uint32_t VertexCount = 0;
    uint32_t FirstVertex = 0;
    const FShaderUniform* ViewProjectionUniform = nullptr;
    const TArray<FDrawTextureBinding>* TextureBindings = nullptr;
};

RenderCore_API int32_t CompareDrawPacketState(
    const FDrawPacketStateView& A,
    const FDrawPacketStateView& B);

// Tracks state already recorded into an FRenderPass so consecutive draw packets
// can skip redundant pipeline, buffer, program, texture and uniform work.
// Call Reset() whenever another code path records into the same pass between
// emissions, because the cache mirrors the pass's own consecutive state.
class RenderCore_API FDrawEmitState
{
public:
    void Reset();
    bool IsValid() const { return bValid; }

    // Emits one packet, reusing whatever the previous call already bound.
    // Cache state is committed only after the draw was recorded successfully.
    // Returns true when the draw command was recorded.
    bool EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet);

private:
    struct FTextureBindingState
    {
        uint8_t Stage = 0;
        FString SamplerName;
        const FTexture* Texture = nullptr;
        uint64_t TextureGeneration = 0;
    };

    struct FUniformBindingState
    {
        // Reflected parameter identity within the currently cached program.
        // The program and its reflected parameter array stay alive for the
        // lifetime of this cache entry, so schema comparisons avoid string
        // copies while still detecting reordered or renamed uniforms.
        const FShaderProgramParameter* Parameter = nullptr;
        uint16_t Count = 1;
        uint32_t Offset = 0;
        uint32_t Size = 0;
    };

    bool bValid = false;
    FRenderPipelineState PipelineState;
    const FShaderProgram* Program = nullptr;
    uint64_t ProgramGeneration = 0;
    const FVertexBuffer* VertexBuffer = nullptr;
    uint64_t VertexBufferGeneration = 0;
    FRenderVertexLayout VertexLayout;
    const FIndexBuffer* IndexBuffer = nullptr;
    uint64_t IndexBufferGeneration = 0;
    bool bIndexBufferBound = false;
    TArray<FTextureBindingState> TextureBindings;
    int32_t TextureBindingCount = 0;
    TArray<FUniformBindingState> UniformBindings;
    int32_t UniformBindingCount = 0;
    TArray<uint8_t> UniformData;
    // Packet-local uniform bindings validated once, then reused by the emitter's
    // comparisons, writes and state-cache commit.
    TArray<const FDrawUniformBinding*> EffectiveUniforms;
    // Reflected parameter resolved during validation for each effective uniform.
    TArray<const FShaderProgramParameter*> EffectiveParameters;
    // Per-binding changed flags computed once during schema/data comparison and
    // reused when writing only the values that differ from the previous draw.
    TArray<uint8_t> UniformChanged;
    // Effective byte ranges for each reflected constant buffer in the current packet.
    TArray<uint32_t> UniformBufferSizes;
    // Constant buffers containing at least one changed uniform in this packet.
    TArray<uint8_t> UniformBufferChanged;
};

// A submission-ordered list of draw packets shared by scene and UI drawing.
// Sorting is opt-in through FDrawSortPolicy; the default preserves exact
// submission order. Consecutive packets skip state changes and uniform uploads
// that are already active. Packet and sort scratch storage is reused by Clear().
class RenderCore_API FDrawList
{
public:
    void Clear();
    void Reserve(int32_t Capacity);
    bool IsEmpty() const { return PacketCount == 0; }
    int32_t Num() const { return PacketCount; }

    FDrawPacket& AddPacket();
    void AddPacket(FDrawPacket&& Packet);
    FDrawPacket& GetPacket(int32_t Index) { return Packets[Index]; }
    const FDrawPacket& GetPacket(int32_t Index) const { return Packets[Index]; }

    // Registers resources that need barriers before BeginRenderPass (for example,
    // indirect argument buffers). Call this after building packets and before Begin().
    bool PrepareForPass(FRenderPass& Pass) const;

    // Records the list into an active pass using the safe default policy
    // (submission order is preserved).
    void Emit(FRenderPass& Pass);
    void Emit(FRenderPass& Pass, const FDrawSortPolicy& Policy);

    // Same as Emit, but reuses a caller-owned state cache across consecutive
    // lists recorded into the same pass.
    void Emit(FRenderPass& Pass, FDrawEmitState& State);
    void Emit(FRenderPass& Pass, FDrawEmitState& State, const FDrawSortPolicy& Policy);

    // Records a single packet in its canonical binding order. Exposed so
    // higher layers can emit specialized packets through the same contract.
    static bool EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet);
    static bool EmitPacket(FRenderPass& Pass, FDrawEmitState& State, const FDrawPacket& Packet);

private:
    FDrawPacket& AcquirePacketSlot();

    TArray<FDrawPacket> Packets;
    int32_t PacketCount = 0;
    // Number of leading packet slots already reset by Clear(). AcquirePacketSlot
    // can then reuse them without resetting the same packet twice.
    int32_t CleanPacketCount = 0;
    TArray<int32_t> ScratchReorderable;
    TArray<int32_t> ScratchOrdered;
};
