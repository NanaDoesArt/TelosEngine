#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/DrawPacket.h"
#include "Containers/Array.h"
#include "Containers/String.h"

#include <utility>

class FRenderPass;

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
    // Returns true when the draw command was recorded.
    bool EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet);

private:
    struct FTextureBindingState
    {
        uint8_t Stage = 0;
        FString SamplerName;
        const FTexture* Texture = nullptr;
    };

    struct FUniformBindingState
    {
        FString Name;
        uint16_t Count = 1;
        TArray<uint8_t> Data;
    };

    bool bValid = false;
    FRenderPipelineState PipelineState;
    const FShaderProgram* Program = nullptr;
    const FVertexBuffer* VertexBuffer = nullptr;
    FRenderVertexLayout VertexLayout;
    const FIndexBuffer* IndexBuffer = nullptr;
    bool bIndexBufferBound = false;
    TArray<FTextureBindingState> TextureBindings;
    TArray<FUniformBindingState> UniformBindings;
};

// A submission-ordered list of draw packets shared by scene and UI drawing.
// Opaque packets (no blending) are stably sorted by an exact structured
// pipeline/shader/resource state key when emitted; blended packets keep their
// submission order and are emitted after the opaque packets. Consecutive
// packets skip state changes and uniform uploads that are already active.
class RenderCore_API FDrawList
{
public:
    void Clear() { Packets.Empty(); }
    void Reserve(int32_t Capacity) { Packets.Reserve(Capacity); }
    bool IsEmpty() const { return Packets.IsEmpty(); }
    int32_t Num() const { return Packets.Num(); }

    FDrawPacket& AddPacket() { return Packets.Emplace(); }
    void AddPacket(FDrawPacket&& Packet) { Packets.Add(std::move(Packet)); }

    const TArray<FDrawPacket>& GetPackets() const { return Packets; }

    // Records the list into an active pass: sorted opaque packets first, then
    // blended packets in original submission order.
    void Emit(FRenderPass& Pass) const;

    // Same as Emit, but reuses a caller-owned state cache across consecutive
    // lists recorded into the same pass.
    void Emit(FRenderPass& Pass, FDrawEmitState& State) const;

    // Records a single packet in its canonical binding order. Exposed so
    // higher layers can emit specialized packets through the same contract.
    static void EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet);
    static void EmitPacket(FRenderPass& Pass, FDrawEmitState& State, const FDrawPacket& Packet);

private:
    TArray<FDrawPacket> Packets;
};
