#include "RenderCore/DrawItem.h"

bool FDrawItem::BuildDrawPacket(
    FShaderProgram& ResolvedProgram,
    FDrawPacket& OutPacket,
    const TSharedPtr<FShaderProgram>& ProgramOwner) const
{
    // A draw-list slot is reusable. Always clear it first so a failed build cannot
    // leave bindings from the previous occupant available to a later emission.
    OutPacket.ResetForReuse();

    if (!ResolvedProgram.IsValid() || ResolvedProgram.IsCompute()
        || !VertexBuffer.IsValid() || !VertexBuffer->IsValid()
        || (IndexCount > 0 && (!IndexBuffer.IsValid() || !IndexBuffer->IsValid())))
    {
        return false;
    }

    if (ProgramOwner.IsValid() && ProgramOwner.Get() != &ResolvedProgram)
        return false;

    // Material-authored shader state selects the material pipeline. Legacy/basic
    // draw items use their own pipeline while still sharing the same packet path.
    const bool bHasMaterialProgram =
        Material.GetShaderSource().IsGraphics() || Material.GetProgram().IsValid();
    OutPacket.BorrowTextureBindings(TextureBindings);

    bool bMaterialApplied = true;
    if (bHasMaterialProgram)
    {
        bMaterialApplied = ProgramOwner.IsValid()
            ? Material.Apply(OutPacket, ResolvedProgram, ProgramOwner)
            : Material.Apply(OutPacket, ResolvedProgram);
    }
    else
    {
        OutPacket.BorrowProgram(ResolvedProgram);
        OutPacket.PipelineState = PipelineState;
    }

    if (!bMaterialApplied)
    {
        OutPacket.ResetForReuse();
        return false;
    }

    // Keep the resource owners on the draw item. FDrawEmitState transfers an
    // owner to the render pass when the resource is first bound, retaining it
    // through the GPU frame fence without a shared-pointer copy per packet.
    OutPacket.BorrowVertexBuffer(VertexBuffer);
    if (IndexCount > 0)
    {
        OutPacket.bIndexed = true;
        OutPacket.BorrowIndexBuffer(IndexBuffer);
        OutPacket.IndexCount = IndexCount;
        OutPacket.FirstIndex = FirstIndex;
    }
    OutPacket.VertexCount = VertexCount;
    OutPacket.FirstVertex = FirstVertex;
    return true;
}

bool FDrawItem::IsRenderable() const
{
    if (!bVisible || !VertexBuffer.IsValid() || !VertexBuffer->IsValid())
        return false;

    const bool bHasPrimitiveProgram = Program.IsValid() && Program->IsValid();
    const bool bHasMaterialProgram =
        Material.GetProgram().IsValid() && Material.GetProgram()->IsValid();
    const bool bHasShaderSource =
        Material.GetShaderSource().IsGraphics() || ShaderSource.IsGraphics();
    if (!bHasPrimitiveProgram && !bHasMaterialProgram && !bHasShaderSource)
        return false;

    const FRenderVertexBufferDesc& VertexDesc = VertexBuffer->GetDesc();
    if (!VertexDesc.Layout.IsValid() || VertexDesc.Layout.Stride == 0)
        return false;

    const uint64_t AvailableVertices = VertexDesc.Size / VertexDesc.Layout.Stride;
    if (IndexCount > 0)
    {
        if (!IndexBuffer.IsValid() || !IndexBuffer->IsValid())
            return false;
        const uint64_t IndexStride = IndexBuffer->GetDesc().b32BitIndices
            ? sizeof(uint32_t) : sizeof(uint16_t);
        const uint64_t AvailableIndices = IndexBuffer->GetDesc().Size / IndexStride;
        return static_cast<uint64_t>(FirstIndex) + IndexCount <= AvailableIndices;
    }

    return VertexCount > 0
        && static_cast<uint64_t>(FirstVertex) + VertexCount <= AvailableVertices;
}

bool FDrawItem::HasSameResourceBindings(const FDrawItem& Other) const
{
    if (VertexBuffer.Get() != Other.VertexBuffer.Get()
        || (VertexBuffer.IsValid() && Other.VertexBuffer.IsValid()
            && VertexBuffer->GetGeneration() != Other.VertexBuffer->GetGeneration())
        || IndexBuffer.Get() != Other.IndexBuffer.Get()
        || (IndexBuffer.IsValid() && Other.IndexBuffer.IsValid()
            && IndexBuffer->GetGeneration() != Other.IndexBuffer->GetGeneration())
        || Program.Get() != Other.Program.Get()
        || !Material.HasSameTextureResources(Other.Material)
        || (Program.IsValid() && Other.Program.IsValid()
            && Program->GetResourceGeneration() != Other.Program->GetResourceGeneration()))
    {
        return false;
    }

    if (TextureBindings.Num() != Other.TextureBindings.Num())
        return false;

    for (int32_t Index = 0; Index < TextureBindings.Num(); ++Index)
    {
        const FDrawTextureBinding& A = TextureBindings[Index];
        const FDrawTextureBinding& B = Other.TextureBindings[Index];
        if (A.Stage != B.Stage
            || A.SamplerUniform.GetDesc().Name != B.SamplerUniform.GetDesc().Name
            || A.Texture.Get() != B.Texture.Get()
            || (A.Texture.IsValid() && B.Texture.IsValid()
                && A.Texture->GetGeneration() != B.Texture->GetGeneration()))
        {
            return false;
        }
    }
    return true;
}
