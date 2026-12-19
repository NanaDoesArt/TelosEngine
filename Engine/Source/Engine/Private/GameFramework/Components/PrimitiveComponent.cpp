#include "GameFramework/Components/PrimitiveComponent.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"

bool WPrimitiveComponent::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexBufferDesc& Desc,
    const void* InitialData)
{
    FThreadContext::CheckGameThread("bool WPrimitiveComponent::CreateVertexBuffer");
    TSharedPtr<FVertexBuffer> Buffer = MakeShared<FVertexBuffer>();
    if (!Buffer->Create(Device, Desc, InitialData))
        return false;

    OwnedVertexBuffer = eastl::move(Buffer);
    RenderData.VertexBufferOwner = OwnedVertexBuffer;
    RenderData.VertexBuffer = OwnedVertexBuffer.Get();
    MarkRenderStateDirty();
    return true;
}

bool WPrimitiveComponent::CreateIndexBuffer(
    FRenderDevice& Device,
    const FRenderIndexBufferDesc& Desc,
    const void* InitialData)
{
    FThreadContext::CheckGameThread("bool WPrimitiveComponent::CreateIndexBuffer");
    TSharedPtr<FIndexBuffer> Buffer = MakeShared<FIndexBuffer>();
    if (!Buffer->Create(Device, Desc, InitialData))
        return false;

    OwnedIndexBuffer = eastl::move(Buffer);
    RenderData.IndexBufferOwner = OwnedIndexBuffer;
    RenderData.IndexBuffer = OwnedIndexBuffer.Get();
    MarkRenderStateDirty();
    return true;
}

void WPrimitiveComponent::SetVertexBuffer(FVertexBuffer* Buffer)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetVertexBuffer");
    if (OwnedVertexBuffer.Get() != Buffer)
        OwnedVertexBuffer.Reset();
    RenderData.VertexBufferOwner = OwnedVertexBuffer;
    RenderData.VertexBuffer = Buffer;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetIndexBuffer(FIndexBuffer* Buffer)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetIndexBuffer");
    if (OwnedIndexBuffer.Get() != Buffer)
        OwnedIndexBuffer.Reset();
    RenderData.IndexBufferOwner = OwnedIndexBuffer;
    RenderData.IndexBuffer = Buffer;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetProgram(FShaderProgram* Program)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetProgram");
    RenderData.Program = Program;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetShaderSource(const FShaderProgramSourceDesc& Source)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetShaderSource");
    RenderData.ShaderSource = Source;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetViewProjectionUniform(FShaderUniform* Uniform)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetViewProjectionUniform");
    RenderData.ViewProjectionUniform = Uniform;
    MarkRenderStateDirty();
}

bool WPrimitiveComponent::SetViewProjectionUniformName(const char* UniformName)
{
    FThreadContext::CheckGameThread("bool WPrimitiveComponent::SetViewProjectionUniformName");
    FShaderUniformDesc Desc;
    Desc.Name = UniformName ? FString(UniformName) : FString();
    if (!OwnedViewProjectionUniform.Create(Desc))
        return false;

    RenderData.ViewProjectionUniform = &OwnedViewProjectionUniform;
    MarkRenderStateDirty();
    return true;
}

void WPrimitiveComponent::SetWorldTransformUniform(FShaderUniform* Uniform)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetWorldTransformUniform");
    RenderData.WorldTransformUniform = Uniform;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetBaseColor(FShaderUniform* Sampler, FTexture* Texture)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetBaseColor");
    RenderData.BaseColorSampler = Sampler;
    RenderData.BaseColorTexture = Texture;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetPipelineState(const FRenderPipelineState& State)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetPipelineState");
    RenderData.PipelineState = State;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetGeometryRange(uint32_t InVertexCount, uint32_t InFirstVertex)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetGeometryRange");
    RenderData.VertexCount = InVertexCount;
    RenderData.FirstVertex = InFirstVertex;
    RenderData.IndexCount = 0;
    RenderData.FirstIndex = 0;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetIndexedGeometryRange(uint32_t InIndexCount, uint32_t InFirstIndex)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetIndexedGeometryRange");
    RenderData.IndexCount = InIndexCount;
    RenderData.FirstIndex = InFirstIndex;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetWorldTransform(const float* Matrix)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetWorldTransform");
    if (!Matrix)
        return;

    for (uint32_t Index = 0; Index < 16; ++Index)
        RenderData.WorldTransform[Index] = Matrix[Index];
    MarkRenderTransformDirty();
}

void WPrimitiveComponent::SetBounds(const FVector3f& Center, float Radius)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetBounds");
    RenderData.BoundsCenter[0] = Center.X;
    RenderData.BoundsCenter[1] = Center.Y;
    RenderData.BoundsCenter[2] = Center.Z;
    RenderData.BoundsRadius = Radius;
    RenderData.bHasBounds = Radius >= 0.0f;
    MarkRenderTransformDirty();
}

void WPrimitiveComponent::SetVisibilityMask(uint32_t Mask)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetVisibilityMask");
    RenderData.VisibilityMask = Mask;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetVisible(bool bInVisible)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetVisible");
    RenderData.bVisible = bInVisible;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetMeshGeometry(
    const TSharedPtr<FVertexBuffer>& InVertexBuffer,
    const TSharedPtr<FIndexBuffer>& InIndexBuffer,
    uint32_t InVertexCount,
    uint32_t InIndexCount)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetMeshGeometry");

    OwnedVertexBuffer = InVertexBuffer;
    OwnedIndexBuffer = InIndexBuffer;
    RenderData.VertexBufferOwner = OwnedVertexBuffer;
    RenderData.VertexBuffer = OwnedVertexBuffer.Get();
    RenderData.IndexBufferOwner = OwnedIndexBuffer;
    RenderData.IndexBuffer = OwnedIndexBuffer.Get();
    RenderData.VertexCount = InVertexCount;
    RenderData.IndexCount = InIndexCount;
    RenderData.FirstVertex = 0;
    RenderData.FirstIndex = 0;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::OnRegister()
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::OnRegister");
    if (RWorld* World = GetRegisteredWorld())
        World->RegisterPrimitiveComponent(*this);
}

void WPrimitiveComponent::OnUnregister()
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::OnUnregister");
    if (RWorld* World = GetRegisteredWorld())
        World->UnregisterPrimitiveComponent(GetUniqueID());
}

void WPrimitiveComponent::MarkRenderStateDirty()
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::MarkRenderStateDirty");
    if (RWorld* World = GetRegisteredWorld())
        World->UpdatePrimitiveComponent(*this);
}

void WPrimitiveComponent::MarkRenderTransformDirty()
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::MarkRenderTransformDirty");
    // The initial proxy carries transform and bounds together; a later stage can
    // split transform-only updates from material and geometry changes.
    MarkRenderStateDirty();
}
