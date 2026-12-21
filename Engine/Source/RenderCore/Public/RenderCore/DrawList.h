#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/DrawPacket.h"
#include "Containers/Array.h"

#include <utility>

class FRenderPass;

// A submission-ordered list of draw packets shared by scene and UI drawing.
// Opaque packets (no blending) are stably sorted by pipeline, shader and
// resource state when emitted; blended packets keep their submission order and
// are emitted after the opaque packets.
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

    // Records a single packet in its canonical binding order. Exposed so
    // higher layers can emit specialized packets through the same contract.
    static void EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet);

private:
    TArray<FDrawPacket> Packets;
};
