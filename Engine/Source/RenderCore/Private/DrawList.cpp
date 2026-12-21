#include "RenderCore/DrawList.h"

#include "Logging/Log.h"
#include "RenderCore/RenderTargetResource.h"

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace
{
    void MixU64(uint64_t& Key, uint64_t Value)
    {
        Key ^= Value;
        Key *= 1099511628211ull;
    }

    void MixFloat(uint64_t& Key, float Value)
    {
        uint32_t Bits = 0;
        std::memcpy(&Bits, &Value, sizeof(Bits));
        MixU64(Key, static_cast<uint64_t>(Bits));
    }

    void MixString(uint64_t& Key, const char* Value)
    {
        if (!Value)
        {
            MixU64(Key, 0);
            return;
        }
        for (const unsigned char* Cursor = reinterpret_cast<const unsigned char*>(Value);
             *Cursor; ++Cursor)
        {
            MixU64(Key, static_cast<uint64_t>(*Cursor));
        }
        MixU64(Key, 0);
    }

    void MixStencilFace(uint64_t& Key, const FRenderStencilFaceState& Face)
    {
        MixU64(Key, static_cast<uint64_t>(Face.Compare));
        MixU64(Key, static_cast<uint64_t>(Face.StencilFail));
        MixU64(Key, static_cast<uint64_t>(Face.DepthFail));
        MixU64(Key, static_cast<uint64_t>(Face.Pass));
    }

    uint64_t HashDrawPacketState(const FDrawPacket& Packet)
    {
        uint64_t Key = 1469598103934665603ull;
        MixU64(Key, reinterpret_cast<uint64_t>(
            Packet.Program.IsValid() ? Packet.Program.Get() : nullptr));

        const FRenderPipelineState& State = Packet.PipelineState;
        MixU64(Key, static_cast<uint64_t>(State.CullMode));
        MixU64(Key, static_cast<uint64_t>(State.DepthCompare));
        MixU64(Key, static_cast<uint64_t>(State.bDepthTest));
        MixU64(Key, static_cast<uint64_t>(State.bDepthWrite));
        MixU64(Key, static_cast<uint64_t>(State.bBlendEnabled));
        MixU64(Key, static_cast<uint64_t>(State.FrontFace));
        MixU64(Key, static_cast<uint64_t>(State.PolygonMode));
        MixU64(Key, static_cast<uint64_t>(State.bDepthClampEnabled));
        MixU64(Key, static_cast<uint64_t>(State.bDepthBiasEnabled));
        MixFloat(Key, State.DepthBiasConstant);
        MixFloat(Key, State.DepthBiasSlope);
        MixFloat(Key, State.DepthBiasClamp);
        MixU64(Key, static_cast<uint64_t>(State.bStencilTest));
        MixU64(Key, static_cast<uint64_t>(State.StencilReadMask));
        MixU64(Key, static_cast<uint64_t>(State.StencilWriteMask));
        MixStencilFace(Key, State.FrontStencil);
        MixStencilFace(Key, State.BackStencil);
        MixU64(Key, static_cast<uint64_t>(State.bAlphaToCoverage));
        MixU64(Key, static_cast<uint64_t>(State.SampleCount));
        MixU64(Key, static_cast<uint64_t>(State.ColorBlendStates.Num()));
        for (const FRenderBlendAttachmentState& Blend : State.ColorBlendStates)
        {
            MixU64(Key, static_cast<uint64_t>(Blend.bEnabled));
            MixU64(Key, static_cast<uint64_t>(Blend.SourceColor));
            MixU64(Key, static_cast<uint64_t>(Blend.DestinationColor));
            MixU64(Key, static_cast<uint64_t>(Blend.ColorOperation));
            MixU64(Key, static_cast<uint64_t>(Blend.SourceAlpha));
            MixU64(Key, static_cast<uint64_t>(Blend.DestinationAlpha));
            MixU64(Key, static_cast<uint64_t>(Blend.AlphaOperation));
            MixU64(Key, static_cast<uint64_t>(Blend.WriteMask));
        }

        MixU64(Key, reinterpret_cast<uint64_t>(
            Packet.VertexBuffer.IsValid() ? Packet.VertexBuffer.Get() : nullptr));
        MixU64(Key, reinterpret_cast<uint64_t>(
            Packet.IndexBuffer.IsValid() ? Packet.IndexBuffer.Get() : nullptr));

        MixU64(Key, static_cast<uint64_t>(Packet.TextureBindings.Num()));
        for (const FDrawTextureBinding& Binding : Packet.TextureBindings)
        {
            MixU64(Key, static_cast<uint64_t>(Binding.Stage));
            MixString(Key, Binding.SamplerUniform.IsValid()
                ? Binding.SamplerUniform.GetDesc().Name.CStr() : nullptr);
            MixU64(Key, reinterpret_cast<uint64_t>(
                Binding.Texture.IsValid() ? Binding.Texture.Get() : nullptr));
        }
        return Key;
    }

    bool IsPacketRenderable(const FDrawPacket& Packet)
    {
        return Packet.Program.IsValid() && Packet.Program->IsValid()
            && Packet.VertexBuffer.IsValid() && Packet.VertexBuffer->IsValid();
    }
}

void FDrawList::Emit(FRenderPass& Pass) const
{
    struct FSortablePacket
    {
        uint64_t Key = 0;
        const FDrawPacket* Packet = nullptr;
    };

    std::vector<FSortablePacket> OpaquePackets;
    std::vector<const FDrawPacket*> OrderedPackets;
    OpaquePackets.reserve(static_cast<size_t>(Packets.Num()));
    OrderedPackets.reserve(static_cast<size_t>(Packets.Num()));

    for (const FDrawPacket& Packet : Packets)
    {
        if (!IsPacketRenderable(Packet))
            continue;
        if (Packet.IsOpaque())
            OpaquePackets.push_back(FSortablePacket{ HashDrawPacketState(Packet), &Packet });
        else
            OrderedPackets.push_back(&Packet);
    }

    std::stable_sort(OpaquePackets.begin(), OpaquePackets.end(),
        [](const FSortablePacket& A, const FSortablePacket& B)
        {
            return A.Key < B.Key;
        });

    for (const FSortablePacket& Entry : OpaquePackets)
        EmitPacket(Pass, *Entry.Packet);
    for (const FDrawPacket* Packet : OrderedPackets)
        EmitPacket(Pass, *Packet);
}

void FDrawList::EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet)
{
    if (!IsPacketRenderable(Packet))
        return;

    Pass.SetPipelineState(Packet.PipelineState);
    Pass.BindVertexBuffer(Packet.VertexBuffer);
    Pass.BindProgram(Packet.Program);

    for (const FDrawUniformBinding& Binding : Packet.UniformBindings)
    {
        if (!Binding.Uniform.IsValid() || Binding.Data.IsEmpty() || Binding.Count == 0)
            continue;
        if (!Pass.SetUniform(Binding.Uniform, Binding.Data.GetData(), Binding.Count))
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Failed to set uniform '{}' for draw packet.",
                Binding.Uniform.GetDesc().Name.CStr());
        }
    }

    for (const FDrawTextureBinding& Binding : Packet.TextureBindings)
    {
        if (Binding.SamplerUniform.IsValid()
            && Binding.Texture.IsValid()
            && Binding.Texture->IsValid())
        {
            Pass.BindTexture(Binding.Stage, Binding.SamplerUniform, Binding.Texture);
        }
    }

    if (Packet.bIndexed && Packet.IndexBuffer.IsValid())
    {
        Pass.BindIndexBuffer(Packet.IndexBuffer);
        Pass.DrawIndexed(Packet.IndexCount, Packet.FirstIndex);
    }
    else
    {
        Pass.Draw(Packet.VertexCount, Packet.FirstVertex);
    }
}
