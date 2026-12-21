#include "RenderCore/DrawItem.h"

bool FDrawItem::IsRenderable() const
{
    const bool bHasProgram = Program.IsValid() && Program->IsValid();
    const bool bHasShaderSource =
        (!ShaderSource.VertexSourcePath.IsEmpty() || !ShaderSource.VertexSource.IsEmpty())
        && (!ShaderSource.FragmentSourcePath.IsEmpty() || !ShaderSource.FragmentSource.IsEmpty())
        && !ShaderSource.VertexEntryPoint.IsEmpty()
        && !ShaderSource.FragmentEntryPoint.IsEmpty();

    if (!bVisible || (!bHasProgram && !bHasShaderSource)
        || !VertexBuffer.IsValid() || !VertexBuffer->IsValid())
    {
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
        || IndexBuffer.Get() != Other.IndexBuffer.Get()
        || Program.Get() != Other.Program.Get())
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
            || A.Texture.Get() != B.Texture.Get())
        {
            return false;
        }
    }
    return true;
}
