#include "RenderCore/DrawItem.h"

bool FDrawItem::BuildDrawPacket(
    FShaderProgram& ResolvedProgram,
    FDrawPacket& OutPacket,
    const TSharedPtr<FShaderProgram>& ProgramOwner) const
{
    // FDrawList hands out an already-reset slot. Avoid clearing its retained
    // packet storage a second time on this per-draw hot path.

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
    const bool bHasMaterialProgram = Material.IsValid()
        && (Material->GetShaderSource().IsGraphics() || Material->GetProgram().IsValid());
    OutPacket.BorrowTextureBindings(TextureBindings);

    bool bMaterialApplied = true;
    if (bHasMaterialProgram)
    {
        bMaterialApplied = ProgramOwner.IsValid()
            ? Material->Apply(OutPacket, ResolvedProgram, ProgramOwner)
            : Material->Apply(OutPacket, ResolvedProgram);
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

    // The packet transfers the resolved program owner to FRenderPass, which
    // retains it through the active frame fence. This also covers legacy
    // source-based items whose program is owned only by the renderer cache.
    if (ProgramOwner.IsValid())
        OutPacket.Program = ProgramOwner;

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
        OutPacket.VertexOffset = VertexOffset;
        if (IndirectDrawCount != 0)
        {
            if (!IndirectArguments.IsValid())
            {
                OutPacket.ResetForReuse();
                return false;
            }
            OutPacket.BorrowIndirectArguments(IndirectArguments);
            OutPacket.IndirectDrawCount = IndirectDrawCount;
            OutPacket.TileBounds = TileBounds;
            OutPacket.TileCommandSource = TileCommandSource;
            OutPacket.TileVisibilityProgram = TileVisibilityProgram;
        }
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
    const bool bHasMaterialProgram = Material.IsValid()
        && Material->GetProgram().IsValid()
        && Material->GetProgram()->IsValid();
    const bool bHasShaderSource =
        (Material.IsValid() && Material->GetShaderSource().IsGraphics())
        || (ShaderSource.IsValid() && ShaderSource->IsGraphics());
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
        if (static_cast<uint64_t>(FirstIndex) + IndexCount > AvailableIndices)
            return false;

        // Positive base vertices are used to address tiled ranges packed into
        // one shared vertex buffer. Validate that the tile's vertex interval
        // remains inside the bound buffer allocation.
        if (VertexOffset >= 0 && VertexCount > 0
            && static_cast<uint64_t>(VertexOffset) + VertexCount > AvailableVertices)
        {
            return false;
        }
        if (IndirectDrawCount != 0)
        {
            const bool bValidIndirectArguments = IndirectArguments.IsValid()
                && IndirectArguments->IsValid()
                && IndirectArguments->GetDesc().bIndirectArguments;
            const bool bValidVisibility = !TileVisibilityProgram.IsValid()
                || (TileVisibilityProgram->IsValid() && TileVisibilityProgram->IsCompute()
                    && TileBounds.IsValid() && TileBounds->IsValid()
                    && TileCommandSource.IsValid() && TileCommandSource->IsValid());
            return bValidIndirectArguments && bValidVisibility;
        }
        return !IndirectArguments.IsValid();
    }

    return VertexCount > 0
        && static_cast<uint64_t>(FirstVertex) + VertexCount <= AvailableVertices;
}

bool FDrawItem::HasSameResourceBindings(const FDrawItem& Other) const
{
    if (VertexBuffer.Get() != Other.VertexBuffer.Get()
        || IndirectArguments.Get() != Other.IndirectArguments.Get()
        || TileBounds.Get() != Other.TileBounds.Get()
        || TileCommandSource.Get() != Other.TileCommandSource.Get()
        || TileVisibilityProgram.Get() != Other.TileVisibilityProgram.Get()
        || IndirectDrawCount != Other.IndirectDrawCount
        || (VertexBuffer.IsValid() && Other.VertexBuffer.IsValid()
            && VertexBuffer->GetGeneration() != Other.VertexBuffer->GetGeneration())
        || IndexBuffer.Get() != Other.IndexBuffer.Get()
        || (IndexBuffer.IsValid() && Other.IndexBuffer.IsValid()
            && IndexBuffer->GetGeneration() != Other.IndexBuffer->GetGeneration())
        || Program.Get() != Other.Program.Get()
        || (Material.Get() != Other.Material.Get()
            && (!Material.IsValid() || !Other.Material.IsValid()
                || !Material->HasSameTextureResources(*Other.Material)))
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
        FTexture* ATexture = A.GetTexture();
        FTexture* BTexture = B.GetTexture();
        if (A.Stage != B.Stage
            || A.SamplerUniform.GetDesc().Name != B.SamplerUniform.GetDesc().Name
            || ATexture != BTexture
            || (ATexture && ATexture->GetGeneration() != BTexture->GetGeneration()))
        {
            return false;
        }
    }
    return true;
}
