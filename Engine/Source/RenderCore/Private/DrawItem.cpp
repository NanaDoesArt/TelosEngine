#include "RenderCore/DrawItem.h"

bool FDrawItem::IsRenderable() const
{
    if (!bVisible || !VertexBuffer.IsValid() || !VertexBuffer->IsValid())
        return false;

    if (!Program.IsValid() || !Program->IsValid())
    {
        const bool bHasShaderSource =
            (!ShaderSource.VertexSourcePath.IsEmpty() || !ShaderSource.VertexSource.IsEmpty())
            && (!ShaderSource.FragmentSourcePath.IsEmpty() || !ShaderSource.FragmentSource.IsEmpty())
            && !ShaderSource.VertexEntryPoint.IsEmpty()
            && !ShaderSource.FragmentEntryPoint.IsEmpty();
        if (!bHasShaderSource)
            return false;
    }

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
