#include "RenderCore/DrawList.h"

#include "Logging/Log.h"
#include "RenderCore/RenderTargetResource.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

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

    int CompareUniformBindings(const FShaderUniform& A, const FShaderUniform& B)
    {
        if (A.IsValid() != B.IsValid())
            return A.IsValid() ? 1 : -1;
        if (!A.IsValid())
            return 0;
        int Result = CompareCString(A.GetDesc().Name.CStr(), B.GetDesc().Name.CStr());
        if (Result != 0)
            return Result;
        return CompareU64(A.GetDesc().Count, B.GetDesc().Count);
    }

    int CompareTextureBindings(
        const TArray<FDrawTextureBinding>& A,
        const TArray<FDrawTextureBinding>& B)
    {
        int Result = CompareU64(static_cast<uint64_t>(A.Num()), static_cast<uint64_t>(B.Num()));
        if (Result != 0)
            return Result;
        for (int32_t Index = 0; Index < A.Num(); ++Index)
        {
            const FDrawTextureBinding& Left = A[Index];
            const FDrawTextureBinding& Right = B[Index];
            Result = CompareU64(static_cast<uint64_t>(Left.Stage), static_cast<uint64_t>(Right.Stage));
            if (Result != 0)
                return Result;
            Result = CompareUniformBindings(Left.SamplerUniform, Right.SamplerUniform);
            if (Result != 0)
                return Result;
            Result = ComparePointer(Left.GetTexture(), Right.GetTexture());
            if (Result != 0)
                return Result;
            if (Left.GetTexture() && Right.GetTexture())
            {
                Result = CompareU64(Left.GetTexture()->GetGeneration(),
                    Right.GetTexture()->GetGeneration());
                if (Result != 0)
                    return Result;
            }
        }
        return 0;
    }

    int CompareProgramState(const FShaderProgram* A, const FShaderProgram* B)
    {
        int Result = ComparePointer(A, B);
        if (Result != 0)
            return Result;
        if (A && B)
            Result = CompareU64(A->GetResourceGeneration(), B->GetResourceGeneration());
        return Result;
    }

    int CompareVertexBufferState(const FVertexBuffer* A, const FVertexBuffer* B)
    {
        int Result = ComparePointer(A, B);
        if (Result != 0)
            return Result;
        if (A && B)
            Result = CompareU64(A->GetGeneration(), B->GetGeneration());
        return Result;
    }

    int CompareIndexBufferState(const FIndexBuffer* A, const FIndexBuffer* B)
    {
        int Result = ComparePointer(A, B);
        if (Result != 0)
            return Result;
        if (A && B)
            Result = CompareU64(A->GetGeneration(), B->GetGeneration());
        return Result;
    }

    FDrawPacketStateView MakeDrawPacketStateView(const FDrawPacket& Packet)
    {
        return {Packet.GetProgram(), &Packet.PipelineState,
            Packet.GetVertexBuffer(), Packet.GetIndexBuffer(),
            Packet.IndexCount, Packet.FirstIndex, Packet.VertexOffset,
            Packet.VertexCount, Packet.FirstVertex,
            nullptr, &Packet.GetTextureBindings()};
    }

    const FShaderProgramParameter* ResolveEffectiveUniform(
        const FDrawPacket& Packet,
        const FDrawUniformBinding& Binding)
    {
        if (!Packet.GetProgram() || !Binding.Uniform
            || !Binding.Uniform->IsValid()
            || Binding.Count == 0 || Binding.Size == 0)
        {
            return nullptr;
        }

        const FShaderUniformDesc& UniformDesc = Binding.Uniform->GetDesc();
        if (Binding.Count > UniformDesc.Count)
            return nullptr;

        uint32_t ExpectedSize = 0;
        const FShaderProgramParameter* Parameter =
            Packet.GetProgram()->ResolveUniformUpload(
                *Binding.Uniform, Binding.Count, ExpectedSize);
        if (!Parameter || Binding.Size != ExpectedSize
            || Packet.GetUniformData(Binding) == nullptr)
        {
            return nullptr;
        }
        return Parameter;
    }

    bool IsPacketRenderable(
        const FDrawPacket& Packet,
        TArray<const FDrawUniformBinding*>* OutEffectiveUniforms = nullptr,
        TArray<const FShaderProgramParameter*>* OutEffectiveParameters = nullptr)
    {
        if (OutEffectiveUniforms)
            OutEffectiveUniforms->Empty();
        if (OutEffectiveParameters)
            OutEffectiveParameters->Empty();
        if (!Packet.GetProgram() || !Packet.GetProgram()->IsValid()
            || Packet.GetProgram()->IsCompute()
            || !Packet.GetVertexBuffer() || !Packet.GetVertexBuffer()->IsValid()
            || Packet.InstanceCount == 0)
        {
            return false;
        }

        const FRenderVertexBufferDesc& VertexDesc = Packet.GetVertexBuffer()->GetDesc();
        if (!VertexDesc.Layout.IsValid() || VertexDesc.Layout.Stride == 0)
            return false;

        const uint64_t AvailableVertices =
            VertexDesc.Size / static_cast<uint64_t>(VertexDesc.Layout.Stride);
        if (Packet.bIndexed)
        {
            if (!Packet.GetIndexBuffer() || !Packet.GetIndexBuffer()->IsValid()
                || Packet.IndexCount == 0)
            {
                return false;
            }

            const FRenderIndexBufferDesc& IndexDesc = Packet.GetIndexBuffer()->GetDesc();
            const uint64_t IndexStride = IndexDesc.b32BitIndices
                ? sizeof(uint32_t) : sizeof(uint16_t);
            if (IndexDesc.Size < IndexStride)
                return false;

            const uint64_t AvailableIndices = IndexDesc.Size / IndexStride;
            if (static_cast<uint64_t>(Packet.FirstIndex) + Packet.IndexCount
                > AvailableIndices)
            {
                return false;
            }

            if (Packet.IndirectDrawCount != 0)
            {
                const FStorageBuffer* Arguments = Packet.GetIndirectArguments();
                const uint32_t Stride = Packet.IndirectDrawStride;
                if (!Arguments || !Arguments->IsValid()
                    || !Arguments->GetDesc().bIndirectArguments
                    || Stride < 20 || (Stride % 4) != 0
                    || static_cast<uint64_t>(Packet.IndirectDrawCount - 1)
                        > (std::numeric_limits<uint64_t>::max() - 20ull) / Stride)
                {
                    return false;
                }
                const uint64_t RequiredBytes =
                    static_cast<uint64_t>(Packet.IndirectDrawCount - 1) * Stride + 20ull;
                if (RequiredBytes > Arguments->GetDesc().Size)
                    return false;
            }
            else if (Packet.GetIndirectArguments())
            {
                return false;
            }

            if (Packet.VertexOffset >= 0 && Packet.VertexCount > 0
                && static_cast<uint64_t>(Packet.VertexOffset) + Packet.VertexCount
                    > AvailableVertices)
            {
                return false;
            }
        }
        else
        {
            // A packet that carries index geometry must not silently become a
            // non-indexed draw if its index buffer is missing or invalid.
            if (Packet.IndexCount != 0 || Packet.VertexCount == 0
                || static_cast<uint64_t>(Packet.FirstVertex) + Packet.VertexCount
                    > AvailableVertices)
            {
                return false;
            }
        }

        // Resolve reflected uniform upload sizes once per packet. The resulting
        // pointers remain valid for this synchronous emission and are reused by
        // every subsequent uniform operation below.
        for (const FDrawUniformBinding& Binding : Packet.UniformBindings)
        {
            const FShaderProgramParameter* Parameter =
                ResolveEffectiveUniform(Packet, Binding);
            if (!Parameter)
                return false;
            if (OutEffectiveUniforms)
                OutEffectiveUniforms->Add(&Binding);
            if (OutEffectiveParameters)
                OutEffectiveParameters->Add(Parameter);
        }
        return true;
    }
}

int32_t CompareDrawPacketState(const FDrawPacketStateView& A, const FDrawPacketStateView& B)
{
    int Result = CompareProgramState(A.Program, B.Program);
    if (Result != 0) return Result;
    if (A.PipelineState && B.PipelineState)
        Result = ComparePipelineState(*A.PipelineState, *B.PipelineState);
    else if (A.PipelineState != B.PipelineState)
        Result = A.PipelineState ? 1 : -1;
    if (Result != 0) return Result;
    Result = CompareVertexBufferState(A.VertexBuffer, B.VertexBuffer);
    if (Result != 0) return Result;
    Result = CompareIndexBufferState(A.IndexBuffer, B.IndexBuffer);
    if (Result != 0) return Result;

    const uint32_t AGeometry[] = {A.IndexCount, A.FirstIndex, A.VertexCount, A.FirstVertex};
    const uint32_t BGeometry[] = {B.IndexCount, B.FirstIndex, B.VertexCount, B.FirstVertex};
    for (uint32_t Index = 0; Index < 4; ++Index)
    {
        Result = CompareU64(AGeometry[Index], BGeometry[Index]);
        if (Result != 0) return Result;
    }
    if (A.VertexOffset != B.VertexOffset)
        return A.VertexOffset < B.VertexOffset ? -1 : 1;
    if (A.ViewProjectionUniform && B.ViewProjectionUniform)
        Result = CompareUniformBindings(*A.ViewProjectionUniform, *B.ViewProjectionUniform);
    else if (A.ViewProjectionUniform != B.ViewProjectionUniform)
        Result = A.ViewProjectionUniform ? 1 : -1;
    if (Result != 0) return Result;

    static const TArray<FDrawTextureBinding> EmptyBindings;
    return CompareTextureBindings(
        A.TextureBindings ? *A.TextureBindings : EmptyBindings,
        B.TextureBindings ? *B.TextureBindings : EmptyBindings);
}

void FDrawEmitState::Reset()
{
    bValid = false;
    PipelineState.Reset();
    Program = nullptr;
    ProgramGeneration = 0;
    VertexBuffer = nullptr;
    VertexBufferGeneration = 0;
    VertexLayout = FRenderVertexLayout();
    IndexBuffer = nullptr;
    IndexBufferGeneration = 0;
    bIndexBufferBound = false;
    TextureBindingCount = 0;
    UniformBindingCount = 0;
    UniformData.Empty();
    EffectiveUniforms.Empty();
    EffectiveParameters.Empty();
    UniformBufferSizes.Empty();
    UniformBufferChanged.Empty();
}

namespace
{
    bool BuildUniformBufferSizes(
        const FShaderProgram& Program,
        const TArray<const FDrawUniformBinding*>& Uniforms,
        const TArray<const FShaderProgramParameter*>& Parameters,
        TArray<uint32_t>& OutSizes)
    {
        // Include every reflected constant buffer, even when it has no
        // packet-uploaded member. Such buffers keep their full reflected range
        // and still participate in the per-buffer unchanged-slice mask.
        const int32_t BufferCount = Program.GetUniformBufferCount();
        OutSizes.SetNum(BufferCount);
        for (int32_t Index = 0; Index < BufferCount; ++Index)
            OutSizes[Index] = 0;

        for (const FShaderProgramParameter& Parameter : Program.GetParameters())
        {
            if (!Parameter.bUsed
                || Parameter.Kind != ERenderShaderParameterKind::Uniform
                || Parameter.UniformBufferIndex < 0)
            {
                continue;
            }

            uint32_t RequiredSize = Parameter.Size;
            uint32_t ActivePrefixSize = 0;
            bool bHasPacketBinding = false;
            bool bAllBindingsAreActivePrefixes = true;
            for (int32_t BindingIndex = 0; BindingIndex < Parameters.Num(); ++BindingIndex)
            {
                if (Parameters[BindingIndex] != &Parameter)
                    continue;
                if (BindingIndex >= Uniforms.Num() || !Uniforms[BindingIndex])
                    return false;

                bHasPacketBinding = true;
                if (!Uniforms[BindingIndex]->bUseUploadSizeForBufferRange)
                {
                    bAllBindingsAreActivePrefixes = false;
                    continue;
                }
                ActivePrefixSize = std::max(
                    ActivePrefixSize, Uniforms[BindingIndex]->Size);
            }

            // Any ordinary write may leave shader-visible array elements beyond
            // its payload, so trim only when every write explicitly opts in.
            if (bHasPacketBinding && bAllBindingsAreActivePrefixes && ActivePrefixSize != 0)
                RequiredSize = ActivePrefixSize;

            const uint64_t End = static_cast<uint64_t>(Parameter.Offset) + RequiredSize;
            if (End > std::numeric_limits<uint32_t>::max())
                return false;
            const int32_t BufferIndex = Parameter.UniformBufferIndex;
            if (BufferIndex >= OutSizes.Num())
                return false;
            OutSizes[BufferIndex] = std::max(
                OutSizes[BufferIndex], static_cast<uint32_t>(End));
        }
        return true;
    }
}

namespace
{
    bool DispatchTileVisibility(FRenderPass& Pass, const FDrawPacket& Packet)
    {
        if (Packet.IndirectDrawCount == 0 || !Packet.TileVisibilityProgram.IsValid())
            return true;

        FRenderDevice* Device = Pass.GetRenderDevice();
        FShaderProgram& Program = *Packet.TileVisibilityProgram;
        const TSharedPtr<FStorageBuffer>* ArgumentsOwner =
            Packet.GetIndirectArgumentsOwner();
        FStorageBuffer* Arguments = Packet.GetIndirectArguments();
        if (!Device || !Program.IsValid() || !Program.IsCompute()
            || !Packet.TileBounds.IsValid() || !Packet.TileCommandSource.IsValid()
            || !ArgumentsOwner || !ArgumentsOwner->IsValid()
            || !Arguments || ArgumentsOwner->Get() != Arguments)
        {
            return false;
        }

        const FShaderUniform* ViewProjectionUniform =
            Program.FindUniformBinding("u_viewProjection");
        const FShaderUniform* WorldUniform =
            Program.FindUniformBinding("u_worldTransform");
        const FShaderUniform* TileCountUniform =
            Program.FindUniformBinding("u_tileCount");
        if (!ViewProjectionUniform || !ViewProjectionUniform->IsValid()
            || !WorldUniform || !WorldUniform->IsValid()
            || !TileCountUniform || !TileCountUniform->IsValid())
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Tile visibility program is missing one of "
                "u_viewProjection, u_worldTransform or u_tileCount.");
            return false;
        }

        TSharedPtr<FComputePass> ComputePass = MakeShared<FComputePass>();
        if (!ComputePass.IsValid()
            || !ComputePass->Create(*Device, "StaticMeshTileVisibility")
            || !ComputePass->Begin()
            || !ComputePass->WaitForGraphicsRetirement()
            || !ComputePass->BindProgram(Packet.TileVisibilityProgram)
            || !ComputePass->BindStorageBuffer(
                0, 0, Packet.TileBounds, ERHIAccess::Read)
            || !ComputePass->BindStorageBuffer(
                0, 1, Packet.TileCommandSource, ERHIAccess::Read)
            || !ComputePass->BindStorageBuffer(
                0, 2, *ArgumentsOwner, ERHIAccess::ReadWrite)
            || !ComputePass->SetUniform(
                *ViewProjectionUniform, &Packet.TileCullViewProjection, 1)
            || !ComputePass->SetUniform(
                *WorldUniform, &Packet.TileCullWorld, 1)
            || !ComputePass->SetUniform(
                *TileCountUniform, &Packet.IndirectDrawCount, 1)
            || !ComputePass->Dispatch((Packet.IndirectDrawCount + 63u) / 64u, 1, 1)
            || !ComputePass->End())
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Failed to dispatch compute visibility for {} mesh tiles.",
                Packet.IndirectDrawCount);
            return false;
        }

        // The render pass retains the compute pass through its own fence because
        // Submit() still needs the compute timeline fence pointer as a wait.
        return Pass.WaitForComputePass(ComputePass);
    }
}

bool FDrawEmitState::EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet)
{
    if (!IsPacketRenderable(Packet, &EffectiveUniforms, &EffectiveParameters))
    {
        EffectiveUniforms.Empty();
        EffectiveParameters.Empty();
        return false;
    }

    if (!BuildUniformBufferSizes(
            *Packet.GetProgram(), EffectiveUniforms, EffectiveParameters, UniformBufferSizes))
    {
        EffectiveUniforms.Empty();
        EffectiveParameters.Empty();
        return false;
    }

    const uint64_t NextProgramGeneration = Packet.GetProgram()->GetResourceGeneration();
    const uint64_t NextVertexGeneration = Packet.GetVertexBuffer()->GetGeneration();
    const bool bSameProgram = bValid && Program == Packet.GetProgram()
        && ProgramGeneration == NextProgramGeneration;
    const bool bSamePipelineState = bValid && PipelineState == Packet.PipelineState;
    const bool bSameVertexBuffer = bValid && VertexBuffer == Packet.GetVertexBuffer()
        && VertexBufferGeneration == NextVertexGeneration;
    const bool bSameVertexLayout =
        bValid && VertexLayout == Packet.GetVertexBuffer()->GetDesc().Layout;

    int32_t EffectiveTextureCount = 0;
    for (const FDrawTextureBinding& Binding : Packet.GetTextureBindings())
    {
        if (Binding.SamplerUniform.IsValid()
            && Binding.GetTexture()
            && Binding.GetTexture()->IsValid())
        {
            ++EffectiveTextureCount;
        }
    }

    bool bSameTextures =
        bSameProgram && EffectiveTextureCount == TextureBindingCount;
    if (bSameTextures)
    {
        int32_t StateIndex = 0;
        for (const FDrawTextureBinding& Binding : Packet.GetTextureBindings())
        {
            if (!Binding.SamplerUniform.IsValid()
                || !Binding.GetTexture()
                || !Binding.GetTexture()->IsValid())
            {
                continue;
            }
            const FTextureBindingState& Previous = TextureBindings[StateIndex++];
            const uint64_t TextureGeneration = Binding.GetTexture()->GetGeneration();
            if (Previous.Stage != Binding.Stage
                || Previous.SamplerName != Binding.SamplerUniform.GetDesc().Name
                || Previous.Texture != Binding.GetTexture()
                || Previous.TextureGeneration != TextureGeneration)
            {
                bSameTextures = false;
                break;
            }
        }
    }

    const int32_t EffectiveUniformCount = EffectiveUniforms.Num();

    const auto GetCachedUniformData = [this](const FUniformBindingState& State) -> const uint8_t*
    {
        if (State.Size == 0
            || static_cast<uint32_t>(UniformData.Num()) < State.Offset
            || State.Size > static_cast<uint32_t>(UniformData.Num()) - State.Offset)
        {
            return nullptr;
        }
        return UniformData.GetData() + State.Offset;
    };

    bool bSameUniformSchema =
        bSameProgram && EffectiveUniformCount == UniformBindingCount;
    bool bSameUniforms = bSameUniformSchema;
    if (bSameUniformSchema)
    {
        UniformChanged.SetNum(EffectiveUniformCount);
        int32_t StateIndex = 0;
        for (const FDrawUniformBinding* BindingPtr : EffectiveUniforms)
        {
            const FDrawUniformBinding& Binding = *BindingPtr;
            const FUniformBindingState& Previous = UniformBindings[StateIndex];
            const FShaderProgramParameter* Parameter =
                StateIndex < EffectiveParameters.Num()
                    ? EffectiveParameters[StateIndex] : nullptr;
            const uint8_t* PreviousData = GetCachedUniformData(Previous);
            if (Previous.Parameter != Parameter
                || Previous.Count != Binding.Count
                || Previous.Size != Binding.Size
                || PreviousData == nullptr)
            {
                bSameUniformSchema = false;
                bSameUniforms = false;
                break;
            }
            const bool bChanged = std::memcmp(PreviousData, Packet.GetUniformData(Binding),
                static_cast<size_t>(Binding.Size)) != 0;
            UniformChanged[StateIndex] = bChanged ? uint8_t{1} : uint8_t{0};
            if (bChanged)
                bSameUniforms = false;
            ++StateIndex;
        }
    }

    UniformBufferChanged.SetNum(UniformBufferSizes.Num());
    for (int32_t Index = 0; Index < UniformBufferChanged.Num(); ++Index)
        UniformBufferChanged[Index] = 0;

    if (bSameUniformSchema)
    {
        bool bValidChangeMap = true;
        for (int32_t Index = 0; Index < UniformChanged.Num(); ++Index)
        {
            if (UniformChanged[Index] == 0)
                continue;

            const FShaderProgramParameter* Parameter =
                Index < EffectiveParameters.Num() ? EffectiveParameters[Index] : nullptr;
            if (!Parameter || Parameter->UniformBufferIndex < 0
                || Parameter->UniformBufferIndex >= UniformBufferChanged.Num())
            {
                bValidChangeMap = false;
                break;
            }
            UniformBufferChanged[Parameter->UniformBufferIndex] = 1;
        }

        // A malformed reflection-to-buffer mapping must never cause an unchanged
        // buffer to be reused accidentally. Fall back to allocating every buffer.
        if (!bValidChangeMap)
            for (int32_t Index = 0; Index < UniformBufferChanged.Num(); ++Index)
                UniformBufferChanged[Index] = 1;
    }

    const bool bCanReuseProgram =
        bSameProgram && bSamePipelineState && bSameVertexLayout && bSameTextures;

    if (!bSamePipelineState)
        Pass.SetPipelineState(Packet.PipelineState);

    if (!bSameVertexBuffer)
    {
        const TSharedPtr<FVertexBuffer>* BufferOwner = Packet.GetVertexBufferOwner();
        const bool bBound = BufferOwner && BufferOwner->IsValid()
            ? Pass.BindVertexBuffer(*BufferOwner)
            : Pass.BindVertexBuffer(*Packet.GetVertexBuffer());
        if (!bBound)
        {
            Reset();
            return false;
        }
    }

    const bool bProgramBound = !bCanReuseProgram;
    if (bProgramBound)
    {
        if (!(Packet.Program.IsValid()
                ? Pass.BindProgram(Packet.Program, UniformBufferSizes)
                : Pass.BindProgram(*Packet.GetProgram(), UniformBufferSizes)))
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Failed to bind shader program for draw packet.");
            Reset();
            return false;
        }
    }

    const auto WriteUniforms = [&Pass, &Packet, this](
        bool bOnlyChanged) -> bool
    {
        int32_t StateIndex = 0;
        for (const FDrawUniformBinding* BindingPtr : EffectiveUniforms)
        {
            const FDrawUniformBinding& Binding = *BindingPtr;
            const bool bWrite = !bOnlyChanged || UniformChanged[StateIndex] != 0;
            const FShaderProgramParameter* Parameter =
                StateIndex < EffectiveParameters.Num()
                    ? EffectiveParameters[StateIndex] : nullptr;
            ++StateIndex;
            if (!bWrite)
                continue;

            if (!Parameter
                || !Pass.SetUniformResolved(
                    *Parameter, Packet.GetUniformData(Binding), Binding.Size))
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore] Failed to set uniform '{}' for draw packet.",
                    Binding.Uniform ? Binding.Uniform->GetDesc().Name.CStr() : "<null>");
                return false;
            }
        }
        return true;
    };

    if (bProgramBound)
    {
        // BindProgram allocated fresh zeroed slices; upload every effective uniform.
        if (!WriteUniforms(false))
        {
            Reset();
            return false;
        }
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
        if (!Pass.BeginDrawUniforms(
                bPreserve, UniformBufferSizes, UniformBufferChanged))
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Failed to allocate uniform storage for draw packet.");
            Reset();
            return false;
        }
        if (!WriteUniforms(bPreserve))
        {
            Reset();
            return false;
        }
    }

    bool bTextureBound = false;
    if (bProgramBound || !bSameTextures)
    {
        for (const FDrawTextureBinding& Binding : Packet.GetTextureBindings())
        {
            if (Binding.SamplerUniform.IsValid()
                && Binding.GetTexture()
                && Binding.GetTexture()->IsValid())
            {
                if (!(Binding.Texture.IsValid() ? Pass.BindTexture(Binding.Stage, Binding.SamplerUniform, Binding.Texture) : Pass.BindTexture(Binding.Stage, Binding.SamplerUniform, *Binding.GetTexture())))
                {
                    TELOS_LOG(LogCore, Warning,
                        "[RenderCore] Failed to bind texture '{}' for draw packet.",
                        Binding.SamplerUniform.GetDesc().Name.CStr());
                    Reset();
                    return false;
                }
                bTextureBound = true;
            }
        }
    }

    const bool bSameIndexBuffer =
        bValid && bIndexBufferBound && Packet.bIndexed
        && IndexBuffer == Packet.GetIndexBuffer()
        && IndexBufferGeneration == Packet.GetIndexBuffer()->GetGeneration();
    const bool bIndexBoundNow = Packet.bIndexed && !bSameIndexBuffer;
    if (bIndexBoundNow)
    {
        const TSharedPtr<FIndexBuffer>* BufferOwner = Packet.GetIndexBufferOwner();
        const bool bBound = BufferOwner && BufferOwner->IsValid()
            ? Pass.BindIndexBuffer(*BufferOwner)
            : Pass.BindIndexBuffer(*Packet.GetIndexBuffer());
        if (!bBound)
        {
            Reset();
            return false;
        }
    }

    bool bDrawn = false;
    if (Packet.bIndexed && Packet.IndirectDrawCount != 0)
    {
        const TSharedPtr<FStorageBuffer>* ArgumentsOwner =
            Packet.GetIndirectArgumentsOwner();
        FStorageBuffer* Arguments = Packet.GetIndirectArguments();
        const bool bVisibilityReady = DispatchTileVisibility(Pass, Packet);
        const bool bPrepared = bVisibilityReady
            && (ArgumentsOwner && ArgumentsOwner->IsValid()
                ? Pass.PrepareIndirectBuffer(*ArgumentsOwner)
                : (Arguments && Pass.PrepareIndirectBuffer(*Arguments)));
        bDrawn = bPrepared && Arguments
            && Pass.DrawIndexedIndirect(
                *Arguments, 0, Packet.IndirectDrawCount, Packet.IndirectDrawStride);
    }
    else
    {
        bDrawn = Packet.bIndexed
            ? (Packet.InstanceCount == 1
                ? Pass.DrawIndexed(Packet.IndexCount, Packet.FirstIndex, Packet.VertexOffset)
                : Pass.DrawIndexedInstanced(
                    Packet.IndexCount, Packet.InstanceCount, Packet.FirstIndex, 0, Packet.VertexOffset))
            : (Packet.InstanceCount == 1
                ? Pass.Draw(Packet.VertexCount, Packet.FirstVertex)
                : Pass.DrawInstanced(Packet.VertexCount, Packet.InstanceCount, Packet.FirstVertex));
    }
    if (!bDrawn)
    {
        TELOS_LOG(LogCore, Warning,
            "[RenderCore] Failed to record draw command for draw packet.");
        Reset();
        return false;
    }

    // Commit cached state only after setup and submission succeeded.
    PipelineState = Packet.PipelineState;
    Program = Packet.GetProgram();
    // BindTexture may advance the program's resource generation; commit the
    // final generation so the next packet can actually reuse this bind.
    if (bTextureBound)
        ProgramGeneration = Packet.GetProgram()->GetResourceGeneration();
    else
        ProgramGeneration = NextProgramGeneration;
    VertexBuffer = Packet.GetVertexBuffer();
    VertexBufferGeneration = NextVertexGeneration;
    VertexLayout = Packet.GetVertexBuffer()->GetDesc().Layout;
    if (bIndexBoundNow)
    {
        IndexBuffer = Packet.GetIndexBuffer();
        IndexBufferGeneration = Packet.GetIndexBuffer()->GetGeneration();
        bIndexBufferBound = true;
    }

    TextureBindingCount = 0;
    for (const FDrawTextureBinding& Binding : Packet.GetTextureBindings())
    {
        if (!Binding.SamplerUniform.IsValid()
            || !Binding.GetTexture()
            || !Binding.GetTexture()->IsValid())
        {
            continue;
        }
        const int32_t StateIndex = TextureBindingCount++;
        FTextureBindingState* State = StateIndex < TextureBindings.Num()
            ? &TextureBindings[StateIndex]
            : &TextureBindings.Emplace();
        State->Stage = Binding.Stage;
        State->SamplerName = Binding.SamplerUniform.GetDesc().Name;
        State->Texture = Binding.GetTexture();
        State->TextureGeneration = Binding.GetTexture()->GetGeneration();
    }

    UniformBindingCount = 0;
    UniformData.Empty();
    for (const FDrawUniformBinding* BindingPtr : EffectiveUniforms)
    {
        const FDrawUniformBinding& Binding = *BindingPtr;
        const uint8_t* BindingData = Packet.GetUniformData(Binding);
        const int32_t StateIndex = UniformBindingCount++;
        FUniformBindingState* State = StateIndex < UniformBindings.Num()
            ? &UniformBindings[StateIndex]
            : &UniformBindings.Emplace();
        State->Parameter = StateIndex < EffectiveParameters.Num()
            ? EffectiveParameters[StateIndex] : nullptr;
        State->Count = Binding.Count;
        State->Offset = static_cast<uint32_t>(UniformData.Num());
        State->Size = Binding.Size;
        UniformData.Append(BindingData, static_cast<int32_t>(Binding.Size));
    }

    EffectiveUniforms.Empty();
    EffectiveParameters.Empty();
    bValid = true;
    return true;
}

FDrawPacket& FDrawList::AcquirePacketSlot()
{
    if (PacketCount < Packets.Num())
    {
        const int32_t Index = PacketCount++;
        FDrawPacket& Packet = Packets[Index];
        if (Index >= CleanPacketCount)
            Packet.ResetForReuse();
        return Packet;
    }

    ++PacketCount;
    return Packets.Emplace();
}

void FDrawList::Clear()
{
    for (int32_t Index = 0; Index < PacketCount; ++Index)
        Packets[Index].ResetForReuse();
    if (PacketCount > CleanPacketCount)
        CleanPacketCount = PacketCount;
    PacketCount = 0;
}

void FDrawList::Reserve(int32_t Capacity)
{
    if (Capacity > 0)
        Packets.Reserve(Capacity);
}

FDrawPacket& FDrawList::AddPacket()
{
    return AcquirePacketSlot();
}

void FDrawList::AddPacket(FDrawPacket&& Packet)
{
    FDrawPacket& Slot = AcquirePacketSlot();
    Slot = std::move(Packet);
}

bool FDrawList::PrepareForPass(FRenderPass& Pass) const
{
    bool bPreparedAll = true;
    for (int32_t Index = 0; Index < PacketCount; ++Index)
    {
        const FDrawPacket& Packet = Packets[Index];
        if (!Packet.bIndexed || Packet.IndirectDrawCount == 0)
            continue;

        const TSharedPtr<FStorageBuffer>* ArgumentsOwner =
            Packet.GetIndirectArgumentsOwner();
        FStorageBuffer* Arguments = Packet.GetIndirectArguments();
        const bool bPrepared = ArgumentsOwner
            ? (ArgumentsOwner->IsValid() && Pass.PrepareIndirectBuffer(*ArgumentsOwner))
            : (Arguments && Pass.PrepareIndirectBuffer(*Arguments));
        bPreparedAll = bPrepared && bPreparedAll;
    }
    return bPreparedAll;
}

void FDrawList::Emit(FRenderPass& Pass)
{
    FDrawEmitState State;
    Emit(Pass, State, FDrawSortPolicy{});
}

void FDrawList::Emit(FRenderPass& Pass, const FDrawSortPolicy& Policy)
{
    FDrawEmitState State;
    Emit(Pass, State, Policy);
}

void FDrawList::Emit(FRenderPass& Pass, FDrawEmitState& State)
{
    Emit(Pass, State, FDrawSortPolicy{});
}

void FDrawList::Emit(FRenderPass& Pass, FDrawEmitState& State, const FDrawSortPolicy& Policy)
{
    if (!Policy.IsReorderable)
    {
        for (int32_t Index = 0; Index < PacketCount; ++Index)
        {
            // EmitPacket performs the canonical packet validation once.
            State.EmitPacket(Pass, Packets[Index]);
        }
        return;
    }

    const auto SortReorderable = [this]()
    {
        // Sorting indices keeps packet storage stable and avoids per-emit
        // allocation. The index tie-break preserves submission order for equal
        // state keys, matching a stable sort without its temporary buffer.
        std::sort(ScratchReorderable.begin(), ScratchReorderable.end(),
            [this](int32_t A, int32_t B)
            {
                const int Result = CompareDrawPacketState(MakeDrawPacketStateView(Packets[A]), MakeDrawPacketStateView(Packets[B]));
                if (Result != 0)
                    return Result < 0;
                return A < B;
            });
    };

    if (Policy.PhaseOrder == EDrawSortPhaseOrder::ReorderableBeforeOrdered)
    {
        ScratchReorderable.Empty();
        ScratchOrdered.Empty();
        for (int32_t Index = 0; Index < PacketCount; ++Index)
        {
            const FDrawPacket& Packet = Packets[Index];
            if (Policy.IsReorderable(Packet, Policy.UserData))
                ScratchReorderable.Add(Index);
            else
                ScratchOrdered.Add(Index);
        }

        SortReorderable();
        for (int32_t Index : ScratchReorderable)
            State.EmitPacket(Pass, Packets[Index]);
        for (int32_t Index : ScratchOrdered)
            State.EmitPacket(Pass, Packets[Index]);
        return;
    }

    // In the order-preserving mode, every non-reorderable packet is a barrier:
    // only adjacent reorderable runs may be reordered around it.
    ScratchReorderable.Empty();
    ScratchOrdered.Empty();
    const auto FlushReorderableRun = [&]()
    {
        if (ScratchReorderable.IsEmpty())
            return;
        SortReorderable();
        for (int32_t Index : ScratchReorderable)
            State.EmitPacket(Pass, Packets[Index]);
        ScratchReorderable.Empty();
    };

    for (int32_t Index = 0; Index < PacketCount; ++Index)
    {
        const FDrawPacket& Packet = Packets[Index];
        if (Policy.IsReorderable(Packet, Policy.UserData))
        {
            ScratchReorderable.Add(Index);
        }
        else
        {
            FlushReorderableRun();
            State.EmitPacket(Pass, Packet);
        }
    }
    FlushReorderableRun();
}

bool FDrawList::EmitPacket(FRenderPass& Pass, const FDrawPacket& Packet)
{
    FDrawEmitState State;
    return State.EmitPacket(Pass, Packet);
}

bool FDrawList::EmitPacket(FRenderPass& Pass, FDrawEmitState& State, const FDrawPacket& Packet)
{
    return State.EmitPacket(Pass, Packet);
}
