#include "GameFramework/Components/PrimitiveComponent.h"

#include "GameFramework/World.h"

bool WPrimitiveComponent::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRHIVertexBufferDesc& Desc,
    const void* InitialData)
{
    TUniquePtr<FVertexBuffer> Buffer = MakeUnique<FVertexBuffer>();
    if (!Buffer->Create(Device, Desc, InitialData))
        return false;

    OwnedVertexBuffer = eastl::move(Buffer);
    RenderData.VertexBuffer = OwnedVertexBuffer.Get();
    MarkRenderStateDirty();
    return true;
}

bool WPrimitiveComponent::CreateIndexBuffer(
    FRenderDevice& Device,
    const FRHIIndexBufferDesc& Desc,
    const void* InitialData)
{
    TUniquePtr<FIndexBuffer> Buffer = MakeUnique<FIndexBuffer>();
    if (!Buffer->Create(Device, Desc, InitialData))
        return false;

    OwnedIndexBuffer = eastl::move(Buffer);
    RenderData.IndexBuffer = OwnedIndexBuffer.Get();
    MarkRenderStateDirty();
    return true;
}

void WPrimitiveComponent::SetVertexBuffer(FVertexBuffer* Buffer)
{
    if (OwnedVertexBuffer.Get() != Buffer)
        OwnedVertexBuffer.Reset();
    RenderData.VertexBuffer = Buffer;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetIndexBuffer(FIndexBuffer* Buffer)
{
    if (OwnedIndexBuffer.Get() != Buffer)
        OwnedIndexBuffer.Reset();
    RenderData.IndexBuffer = Buffer;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetProgram(FShaderProgram* Program)
{
    RenderData.Program = Program;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetShaderSource(const FShaderProgramSourceDesc& Source)
{
    RenderData.ShaderSource = Source;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetViewProjectionUniform(FShaderUniform* Uniform)
{
    RenderData.ViewProjectionUniform = Uniform;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetWorldTransformUniform(FShaderUniform* Uniform)
{
    RenderData.WorldTransformUniform = Uniform;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetBaseColor(FShaderUniform* Sampler, FTexture* Texture)
{
    RenderData.BaseColorSampler = Sampler;
    RenderData.BaseColorTexture = Texture;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetPipelineState(const FRHIPipelineState& State)
{
    RenderData.PipelineState = State;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetGeometryRange(uint32_t InVertexCount, uint32_t InFirstVertex)
{
    RenderData.VertexCount = InVertexCount;
    RenderData.FirstVertex = InFirstVertex;
    RenderData.IndexCount = 0;
    RenderData.FirstIndex = 0;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetIndexedGeometryRange(uint32_t InIndexCount, uint32_t InFirstIndex)
{
    RenderData.IndexCount = InIndexCount;
    RenderData.FirstIndex = InFirstIndex;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetWorldTransform(const float* Matrix)
{
    if (!Matrix)
        return;

    for (uint32_t Index = 0; Index < 16; ++Index)
        RenderData.WorldTransform[Index] = Matrix[Index];
    MarkRenderTransformDirty();
}

void WPrimitiveComponent::SetBounds(const FVector3f& Center, float Radius)
{
    RenderData.BoundsCenter[0] = Center.X;
    RenderData.BoundsCenter[1] = Center.Y;
    RenderData.BoundsCenter[2] = Center.Z;
    RenderData.BoundsRadius = Radius;
    RenderData.bHasBounds = Radius >= 0.0f;
    MarkRenderTransformDirty();
}

void WPrimitiveComponent::SetVisibilityMask(uint32_t Mask)
{
    RenderData.VisibilityMask = Mask;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetVisible(bool bInVisible)
{
    RenderData.bVisible = bInVisible;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::OnRegister()
{
    if (RWorld* World = GetRegisteredWorld())
        World->RegisterPrimitiveComponent(*this);
}

void WPrimitiveComponent::OnUnregister()
{
    if (RWorld* World = GetRegisteredWorld())
        World->UnregisterPrimitiveComponent(GetUniqueID());
}

void WPrimitiveComponent::MarkRenderStateDirty()
{
    if (RWorld* World = GetRegisteredWorld())
        World->UpdatePrimitiveComponent(*this);
}

void WPrimitiveComponent::MarkRenderTransformDirty()
{
    // The initial proxy carries transform and bounds together; a later stage can
    // split transform-only updates from material and geometry changes.
    MarkRenderStateDirty();
}
