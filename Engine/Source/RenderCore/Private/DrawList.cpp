#include "RenderCore/DrawList.h"

#include "Logging/Log.h"
#include "RenderCore/RenderTargetResource.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace
{
    int CompareU64(uint64_t A, uint64_t B)
    {
        return A < B ? -1 : (A > B ? 1 : 0);
    }

    int CompareFloat(float A, float B)
    {
        uint32_t ABits = 0;
        uint32_t BBits = 0;
        std::memcpy(&ABits, &A, sizeof(ABits));
        std::memcpy(&BBits, &B, sizeof(BBits));
        return CompareU64(ABits, BBits);
    }

    int ComparePointer(const void* A, const void* B)
    {
        return CompareU64(
            static_cast<uint64_t>(reinterpret_cast<uintptr_t>(A)),
            static_cast<uint64_t>(reinterpret_cast<uintptr_t>(B)));
    }

    int CompareCString(const char* A, const char* B)
    {
        const int Result = std::strcmp(A ? A : "", B ? B : "");
        return Result < 0 ? -1 : (Result > 0 ? 1 : 0);
    }

    int CompareStencilFace(
        const FRenderStencilFaceState& A,
        const FRenderStencilFaceState& B)
    {
        int Result = CompareU64(static_cast<uint64_t>(A.Compare),
            static_cast<uint64_t>(B.Compare));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.StencilFail),
            static_cast<uint64_t>(B.StencilFail));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.DepthFail),
            static_cast<uint64_t>(B.DepthFail));
        if (Result != 0)
            return Result;
        return CompareU64(static_cast<uint64_t>(A.Pass),
            static_cast<uint64_t>(B.Pass));
    }

    int CompareBlendAttachment(
        const FRenderBlendAttachmentState& A,
        const FRenderBlendAttachmentState& B)
    {
        int Result = CompareU64(static_cast<uint64_t>(A.bEnabled),
            static_cast<uint64_t>(B.bEnabled));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.SourceColor),
            static_cast<uint64_t>(B.SourceColor));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.DestinationColor),
            static_cast<uint64_t>(B.DestinationColor));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.ColorOperation),
            static_cast<uint64_t>(B.ColorOperation));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.SourceAlpha),
            static_cast<uint64_t>(B.SourceAlpha));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.DestinationAlpha),
            static_cast<uint64_t>(B.DestinationAlpha));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.AlphaOperation),
            static_cast<uint64_t>(B.AlphaOperation));
        if (Result != 0)
            return Result;
        return CompareU64(static_cast<uint64_t>(A.WriteMask),
            static_cast<uint64_t>(B.WriteMask));
    }

    int ComparePipelineState(
        const FRenderPipelineState& A,
        const FRenderPipelineState& B)
    {
        int Result = CompareU64(static_cast<uint64_t>(A.CullMode),
            static_cast<uint64_t>(B.CullMode));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.DepthCompare),
            static_cast<uint64_t>(B.DepthCompare));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.bDepthTest),
            static_cast<uint64_t>(B.bDepthTest));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.bDepthWrite),
            static_cast<uint64_t>(B.bDepthWrite));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.bBlendEnabled),
            static_cast<uint64_t>(B.bBlendEnabled));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.FrontFace),
            static_cast<uint64_t>(B.FrontFace));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.PolygonMode),
            static_cast<uint64_t>(B.PolygonMode));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.bDepthClampEnabled),
            static_cast<uint64_t>(B.bDepthClampEnabled));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.bDepthBiasEnabled),
            static_cast<uint64_t>(B.bDepthBiasEnabled));
        if (Result != 0)
            return Result;
        Result = CompareFloat(A.DepthBiasConstant, B.DepthBiasConstant);
        if (Result != 0)
            return Result;
        Result = CompareFloat(A.DepthBiasSlope, B.DepthBiasSlope);
        if (Result != 0)
            return Result;
        Result = CompareFloat(A.DepthBiasClamp, B.DepthBiasClamp);
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.bStencilTest),
            static_cast<uint64_t>(B.bStencilTest));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.StencilReadMask),
            static_cast<uint64_t>(B.StencilReadMask));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.StencilWriteMask),
            static_cast<uint64_t>(B.StencilWriteMask));
        if (Result != 0)
            return Result;
        Result = CompareStencilFace(A.FrontStencil, B.FrontStencil);
        if (Result != 0)
            return Result;
        Result = CompareStencilFace(A.BackStencil, B.BackStencil);
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.bAlphaToCoverage),
            static_cast<uint64_t>(B.bAlphaToCoverage));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.SampleCount),
            static_cast<uint64_t>(B.SampleCount));
        if (Result != 0)
            return Result;
        Result = CompareU64(static_cast<uint64_t>(A.ColorBlendStates.Num()),
            static_cast<uint64_t>(B.ColorBlendStates.Num()));
        if (Result != 0)
            return Result;
        for (int32_t Index = 0; Index < A.ColorBlendStates.Num(); ++Index)
        {
            Result = CompareBlendAttachment(
                A.ColorBlendStates[Index], B.ColorBlendStates[Index]);
            if (Result != 0)
                return Result;
        }
        return 0;
    }

    const char* GetSamplerName(const FDrawTextureBinding& Binding)
    {
        return Binding.SamplerUniform.IsValid()
            ? Binding.SamplerUniform.GetDesc().Name.CStr()
            : "";
    }

    int CompareTextureBindings(const FDrawPacket& A, const FDrawPacket& B)
    {
        int Result = CompareU64(
            static_cast<uint64_t>(A.TextureBindings.Num()),
            static_cast<uint64_t>(B.TextureBindings.Num()));
        if (Result != 0)
            return Result;

        for (int32_t Index = 0; Index < A.TextureBindings.Num(); ++Index)
        {
            const FDrawTextureBinding& Left = A.TextureBindings[Index];
            const FDrawTextureBinding& Right = B.TextureBindings[Index];
            Result = CompareU64(static_cast<uint64_t>(Left.Stage),
                static_cast<uint64_t>(Right.Stage));
            if (Result != 0)
                return Result;
            Result = CompareCString(GetSamplerName(Left), GetSamplerName(Right));
            if (Result != 0)
                return Result;
            Result = ComparePointer(Left.Texture.Get(), Right.Texture.Get());
            if (Result != 0)
                return Result;
        }
        return 0;
    }

    // Exact lexicographic key for opaque state sorting. No hashing means equal
    // keys always imply equal recorded state, and no bits of the pipeline state
    // or binding stage are silently omitted.
    int CompareDrawPacketState(const FDrawPacket& A, const FDrawPacket& B)
    {
        int Result = ComparePointer(A.Program.Get(), B.Program.Get());
        if (Result != 0)
            return Result;
        Result = ComparePipelineState(A.PipelineState, B.PipelineState);
        if (Result != 0)
            return Result;
        Result = ComparePointer(A.VertexBuffer.Get(), B.VertexBuffer.Get());
        if (Result != 0)
            return Result;
        Result = ComparePointer(A.IndexBuffer.Get(), B.IndexBuffer.Get());
        if (Result != 0)
            return Result;
        return CompareTextureBindings(A, B);
    }

    bool IsPacketRenderable(const FDrawPacket& Packet)
    {
        return Packet.Program.IsValid() && Packet.Program->IsValid()
            && Packet.VertexBuffer.IsValid() && Packet.VertexBuffer->IsValid();
    }
}

void FDrawEmitState::Reset()
{
    bValid = false;
    PipelineState = FRenderPipelineState();
    Program = nullptr;
    VertexBuffer = nullptr;
    VertexLayout = FRenderVertexLayout();
    IndexBuffer = nullptr;
    bIndexBufferBound = false;
    TextureBindings.Empty();
    UniformBindings.Empty();
}

bool FDrawEmitState::EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet)
{
    if (!IsPacketRenderable(Packet))
        return false;

    const bool bSameProgram = bValid && Program == Packet.Program.Get();
    const bool bSamePipelineState = bValid && PipelineState == Packet.PipelineState;
    const bool bSameVertexBuffer = bValid && VertexBuffer == Packet.VertexBuffer.Get();
    const bool bSameVertexLayout =
        bSameProgram && VertexLayout == Packet.VertexBuffer->GetDesc().Layout;

    int32_t EffectiveTextureCount = 0;
    for (const FDrawTextureBinding& Binding : Packet.TextureBindings)
    {
        if (Binding.SamplerUniform.IsValid()
            && Binding.Texture.IsValid()
            && Binding.Texture->IsValid())
        {
            ++EffectiveTextureCount;
        }
    }

    bool bSameTextures =
        bSameProgram && EffectiveTextureCount == TextureBindings.Num();
    if (bSameTextures)
    {
        int32_t StateIndex = 0;
        for (const FDrawTextureBinding& Binding : Packet.TextureBindings)
        {
            if (!Binding.SamplerUniform.IsValid()
                || !Binding.Texture.IsValid()
                || !Binding.Texture->IsValid())
            {
                continue;
            }
            const FTextureBindingState& Previous = TextureBindings[StateIndex++];
            if (Previous.Stage != Binding.Stage
                || Previous.SamplerName != Binding.SamplerUniform.GetDesc().Name
                || Previous.Texture != Binding.Texture.Get())
            {
                bSameTextures = false;
                break;
            }
        }
    }

    int32_t EffectiveUniformCount = 0;
    for (const FDrawUniformBinding& Binding : Packet.UniformBindings)
    {
        if (Binding.Uniform.IsValid() && !Binding.Data.IsEmpty() && Binding.Count > 0)
            ++EffectiveUniformCount;
    }

    bool bSameUniformSchema =
        bSameProgram && EffectiveUniformCount == UniformBindings.Num();
    bool bSameUniforms = bSameUniformSchema;
    if (bSameUniformSchema)
    {
        int32_t StateIndex = 0;
        for (const FDrawUniformBinding& Binding : Packet.UniformBindings)
        {
            if (!Binding.Uniform.IsValid() || Binding.Data.IsEmpty() || Binding.Count == 0)
                continue;
            const FUniformBindingState& Previous = UniformBindings[StateIndex++];
            if (Previous.Name != Binding.Uniform.GetDesc().Name
                || Previous.Count != Binding.Count)
            {
                bSameUniformSchema = false;
                bSameUniforms = false;
                break;
            }
            if (bSameUniforms
                && (Previous.Data.Num() != Binding.Data.Num()
                    || std::memcmp(Previous.Data.GetData(), Binding.Data.GetData(),
                        static_cast<size_t>(Binding.Data.Num())) != 0))
            {
                bSameUniforms = false;
            }
        }
    }

    const bool bCanReuseProgram =
        bSameProgram && bSamePipelineState && bSameVertexLayout && bSameTextures;

    if (!bSamePipelineState)
        Pass.SetPipelineState(Packet.PipelineState);
    if (!bSameVertexBuffer)
        Pass.BindVertexBuffer(Packet.VertexBuffer);

    const bool bProgramBound = !bCanReuseProgram;
    if (bProgramBound)
        Pass.BindProgram(Packet.Program);

    const auto WriteUniforms = [&Pass, &Packet](bool bOnlyChanged,
        const TArray<FUniformBindingState>& PreviousBindings)
    {
        int32_t StateIndex = 0;
        for (const FDrawUniformBinding& Binding : Packet.UniformBindings)
        {
            if (!Binding.Uniform.IsValid() || Binding.Data.IsEmpty() || Binding.Count == 0)
                continue;

            bool bWrite = true;
            if (bOnlyChanged)
            {
                const FUniformBindingState& Previous = PreviousBindings[StateIndex];
                bWrite = Previous.Count != Binding.Count
                    || Previous.Data.Num() != Binding.Data.Num()
                    || std::memcmp(Previous.Data.GetData(), Binding.Data.GetData(),
                        static_cast<size_t>(Binding.Data.Num())) != 0;
            }
            ++StateIndex;
            if (!bWrite)
                continue;

            if (!Pass.SetUniform(Binding.Uniform, Binding.Data.GetData(), Binding.Count))
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore] Failed to set uniform '{}' for draw packet.",
                    Binding.Uniform.GetDesc().Name.CStr());
            }
        }
    };

    if (bProgramBound)
    {
        // BindProgram allocated fresh zeroed slices; upload every effective uniform.
        WriteUniforms(false, UniformBindings);
    }
    else if (bSameUniforms)
    {
        // Identical uniforms can keep referencing the previous draw's slice.
    }
    else
    {
        // Seed the new slice from the previous draw's values when the uniform
        // layout is unchanged, then upload only the values that changed.
        const bool bPreserve = bSameUniformSchema;
        if (!Pass.BeginDrawUniforms(bPreserve))
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Failed to allocate uniform storage for draw packet.");
            Reset();
            return false;
        }
        WriteUniforms(bPreserve, UniformBindings);
    }

    if (bProgramBound || !bSameTextures)
    {
        for (const FDrawTextureBinding& Binding : Packet.TextureBindings)
        {
            if (Binding.SamplerUniform.IsValid()
                && Binding.Texture.IsValid()
                && Binding.Texture->IsValid())
            {
                Pass.BindTexture(Binding.Stage, Binding.SamplerUniform, Binding.Texture);
            }
        }
    }

    const bool bIndexed = Packet.bIndexed && Packet.IndexBuffer.IsValid();
    if (bIndexed && (!bIndexBufferBound || IndexBuffer != Packet.IndexBuffer.Get()))
    {
        Pass.BindIndexBuffer(Packet.IndexBuffer);
        IndexBuffer = Packet.IndexBuffer.Get();
        bIndexBufferBound = true;
    }

    const bool bDrawn = bIndexed
        ? Pass.DrawIndexed(Packet.IndexCount, Packet.FirstIndex)
        : Pass.Draw(Packet.VertexCount, Packet.FirstVertex);

    PipelineState = Packet.PipelineState;
    Program = Packet.Program.Get();
    VertexBuffer = Packet.VertexBuffer.Get();
    VertexLayout = Packet.VertexBuffer->GetDesc().Layout;
    TextureBindings.Empty();
    for (const FDrawTextureBinding& Binding : Packet.TextureBindings)
    {
        if (!Binding.SamplerUniform.IsValid()
            || !Binding.Texture.IsValid()
            || !Binding.Texture->IsValid())
        {
            continue;
        }
        FTextureBindingState& State = TextureBindings.Emplace();
        State.Stage = Binding.Stage;
        State.SamplerName = Binding.SamplerUniform.GetDesc().Name;
        State.Texture = Binding.Texture.Get();
    }
    UniformBindings.Empty();
    for (const FDrawUniformBinding& Binding : Packet.UniformBindings)
    {
        if (!Binding.Uniform.IsValid() || Binding.Data.IsEmpty() || Binding.Count == 0)
            continue;
        FUniformBindingState& State = UniformBindings.Emplace();
        State.Name = Binding.Uniform.GetDesc().Name;
        State.Count = Binding.Count;
        State.Data = Binding.Data;
    }
    bValid = true;
    return bDrawn;
}

void FDrawList::Emit(FRenderPass& Pass) const
{
    FDrawEmitState State;
    Emit(Pass, State);
}

void FDrawList::Emit(FRenderPass& Pass, FDrawEmitState& State) const
{
    std::vector<const FDrawPacket*> OpaquePackets;
    std::vector<const FDrawPacket*> OrderedPackets;
    OpaquePackets.reserve(static_cast<size_t>(Packets.Num()));
    OrderedPackets.reserve(static_cast<size_t>(Packets.Num()));

    for (const FDrawPacket& Packet : Packets)
    {
        if (!IsPacketRenderable(Packet))
            continue;
        if (Packet.IsOpaque())
            OpaquePackets.push_back(&Packet);
        else
            OrderedPackets.push_back(&Packet);
    }

    std::stable_sort(OpaquePackets.begin(), OpaquePackets.end(),
        [](const FDrawPacket* A, const FDrawPacket* B)
        {
            return CompareDrawPacketState(*A, *B) < 0;
        });

    for (const FDrawPacket* Packet : OpaquePackets)
        State.EmitPacket(Pass, *Packet);
    for (const FDrawPacket* Packet : OrderedPackets)
        State.EmitPacket(Pass, *Packet);
}

void FDrawList::EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet)
{
    FDrawEmitState State;
    State.EmitPacket(Pass, Packet);
}

void FDrawList::EmitPacket(FRenderPass& Pass, FDrawEmitState& State, const FDrawPacket& Packet)
{
    State.EmitPacket(Pass, Packet);
}
