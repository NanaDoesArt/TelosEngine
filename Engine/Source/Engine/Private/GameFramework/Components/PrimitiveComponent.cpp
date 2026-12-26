#include "GameFramework/Components/PrimitiveComponent.h"

#include "Async/ThreadContext.h"
#include "GameFramework/World.h"
#include "Serialization.h"

void WPrimitiveComponent::Serialize(FArchive& Ar)
{
    SerializePrimitiveState(Ar, false);
}

void WPrimitiveComponent::SerializePrimitiveState(
    FArchive& Ar,
    bool bGeometryIsAssetBacked)
{
    WSceneComponent::Serialize(Ar);

    Ar << RenderData.VisibilityMask;
    Ar << RenderData.bVisible;
    Ar << bHasGeometryRangeOverride;
    Ar << bGeometryRangeOverrideIsIndexed;
    Ar << GeometryRangeOverrideCount;
    Ar << GeometryRangeOverrideFirst;
    Ar << GeometryRangeOverrideVertexOffset;

    // Shader bindings and other transient render overrides have no saved source.
    // A static-mesh component restores geometry and material state from asset references.
    if (Ar.IsSaving())
    {
        if (RenderData.IndirectArguments.IsValid() ||
            RenderData.TileBounds.IsValid() ||
            RenderData.TileCommandSource.IsValid() ||
            RenderData.TileVisibilityProgram.IsValid() ||
            RenderData.Program.IsValid() ||
            RenderData.ShaderSource.IsValid() ||
            RenderData.ViewProjectionUniformOverride.IsValid() ||
            RenderData.WorldTransformUniform.IsValid() ||
            RenderData.BaseColorSampler.IsValid() ||
            RenderData.BaseColorTexture.IsValid())
        {
            Ar.SetError();
            return;
        }

        // Raw primitives have no asset from which geometry can be rebuilt.
        if (!bGeometryIsAssetBacked &&
            (RenderData.VertexBuffer.IsValid() ||
             RenderData.IndexBuffer.IsValid() ||
             RenderData.ResolvedMaterial.IsValid() ||
             RenderData.VertexCount != 0 ||
             RenderData.IndexCount != 0 ||
             RenderData.bHasBounds))
        {
            Ar.SetError();
        }
    }
}
bool WPrimitiveComponent::CreateVertexBuffer(
    FRenderDevice& Device,
    const FRenderVertexBufferDesc& Desc,
    const void* InitialData)
{
    FThreadContext::CheckGameThread("bool WPrimitiveComponent::CreateVertexBuffer");
    TSharedPtr<FVertexBuffer> Buffer = MakeShared<FVertexBuffer>();
    if (!Buffer->Create(Device, Desc, InitialData))
        return false;

    RenderData.VertexBuffer = eastl::move(Buffer);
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

    RenderData.IndexBuffer = eastl::move(Buffer);
    MarkRenderStateDirty();
    return true;
}

void WPrimitiveComponent::SetVertexBuffer(const TSharedPtr<FVertexBuffer>& Buffer)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetVertexBuffer");
    RenderData.VertexBuffer = Buffer;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetIndexBuffer(const TSharedPtr<FIndexBuffer>& Buffer)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetIndexBuffer");
    RenderData.IndexBuffer = Buffer;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetProgram(const TSharedPtr<FShaderProgram>& Program)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetProgram");
    RenderData.Program = Program;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetShaderSource(const FShaderProgramSourceDesc& Source)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetShaderSource");
    RenderData.ShaderSource =
        MakeShared<FShaderProgramSourceDesc>(Source);
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetViewProjectionUniform(const FShaderUniform& Uniform)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetViewProjectionUniform");
    RenderData.ViewProjectionUniformOverride = Uniform;
    MarkRenderStateDirty();
}

bool WPrimitiveComponent::SetViewProjectionUniformName(const char* UniformName)
{
    FThreadContext::CheckGameThread("bool WPrimitiveComponent::SetViewProjectionUniformName");
    FShaderUniformDesc Desc;
    Desc.Name = UniformName ? FString(UniformName) : FString();
    if (!RenderData.ViewProjectionUniformOverride.Create(Desc))
        return false;
    MarkRenderStateDirty();
    return true;
}

void WPrimitiveComponent::SetWorldTransformUniform(const FShaderUniform& Uniform)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetWorldTransformUniform");
    RenderData.WorldTransformUniform = Uniform;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetBaseColor(
    const FShaderUniform& Sampler, const TSharedPtr<FTexture>& Texture)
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
    bHasGeometryRangeOverride = true;
    bGeometryRangeOverrideIsIndexed = false;
    GeometryRangeOverrideCount = InVertexCount;
    GeometryRangeOverrideFirst = InFirstVertex;
    GeometryRangeOverrideVertexOffset = 0;

    RenderData.VertexCount = InVertexCount;
    RenderData.FirstVertex = InFirstVertex;
    RenderData.IndexCount = 0;
    RenderData.FirstIndex = 0;
    RenderData.VertexOffset = 0;
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetIndexedGeometryRange(
    uint32_t InIndexCount,
    uint32_t InFirstIndex,
    int32_t InVertexOffset)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetIndexedGeometryRange");
    bHasGeometryRangeOverride = true;
    bGeometryRangeOverrideIsIndexed = true;
    GeometryRangeOverrideCount = InIndexCount;
    GeometryRangeOverrideFirst = InFirstIndex;
    GeometryRangeOverrideVertexOffset = InVertexOffset;

    RenderData.IndexCount = InIndexCount;
    RenderData.FirstIndex = InFirstIndex;
    RenderData.VertexOffset = InVertexOffset;
    if (RenderData.IndirectDrawCount != 0)
    {
        // A single range cannot address all tile-local index domains.
        RenderData.IndexCount = 0;
        RenderData.IndirectArguments.Reset();
        RenderData.TileBounds.Reset();
        RenderData.TileCommandSource.Reset();
        RenderData.TileVisibilityProgram.Reset();
        RenderData.IndirectDrawCount = 0;
    }
    MarkRenderStateDirty();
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

    RenderData.VertexBuffer = InVertexBuffer;
    RenderData.IndexBuffer = InIndexBuffer;
    RenderData.IndirectArguments.Reset();
    RenderData.TileBounds.Reset();
    RenderData.TileCommandSource.Reset();
    RenderData.TileVisibilityProgram.Reset();
    RenderData.IndirectDrawCount = 0;
    RenderData.VertexCount = InVertexCount;
    RenderData.IndexCount = InIndexCount;
    RenderData.FirstVertex = 0;
    RenderData.FirstIndex = 0;
    RenderData.VertexOffset = 0;
    ApplyGeometryRangeOverride(InVertexCount, InIndexCount);
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetMeshGeometryAndBounds(
    const TSharedPtr<FVertexBuffer>& InVertexBuffer,
    const TSharedPtr<FIndexBuffer>& InIndexBuffer,
    uint32_t InVertexCount,
    uint32_t InIndexCount,
    const FVector3f& BoundsCenter,
    float BoundsRadius,
    const TSharedPtr<FStorageBuffer>& InIndirectArguments,
    uint32_t InIndirectDrawCount,
    const TSharedPtr<FStorageBuffer>& InTileBounds,
    const TSharedPtr<FStorageBuffer>& InTileCommandSource,
    const TSharedPtr<FShaderProgram>& InTileVisibilityProgram)
{
    FThreadContext::CheckGameThread(
        "void WPrimitiveComponent::SetMeshGeometryAndBounds");

    RenderData.VertexBuffer = InVertexBuffer;
    RenderData.IndexBuffer = InIndexBuffer;
    RenderData.IndirectArguments = InIndirectArguments;
    RenderData.TileBounds = InTileBounds;
    RenderData.TileCommandSource = InTileCommandSource;
    RenderData.TileVisibilityProgram = InTileVisibilityProgram;
    RenderData.IndirectDrawCount = InIndirectDrawCount;
    RenderData.VertexCount = InVertexCount;
    RenderData.IndexCount = InIndexCount;
    RenderData.FirstVertex = 0;
    RenderData.FirstIndex = 0;
    ApplyGeometryRangeOverride(InVertexCount, InIndexCount);
    RenderData.BoundsCenter[0] = BoundsCenter.X;
    RenderData.BoundsCenter[1] = BoundsCenter.Y;
    RenderData.BoundsCenter[2] = BoundsCenter.Z;
    RenderData.BoundsRadius = BoundsRadius;
    RenderData.bHasBounds = BoundsRadius >= 0.0f;
    // Geometry and bounds are one render-state snapshot; publish one update.
    MarkRenderStateDirty();
}

void WPrimitiveComponent::ApplyGeometryRangeOverride(
    uint32_t MeshVertexCount,
    uint32_t MeshIndexCount)
{
    if (!bHasGeometryRangeOverride)
        return;

    const uint32_t AvailableCount = bGeometryRangeOverrideIsIndexed
        ? MeshIndexCount : MeshVertexCount;
    const bool bRangeFits =
        GeometryRangeOverrideFirst <= AvailableCount
        && GeometryRangeOverrideCount <= AvailableCount - GeometryRangeOverrideFirst;

    if (bGeometryRangeOverrideIsIndexed)
    {
        // An incompatible replacement mesh must not expand the draw to its full
        // range. Keep the authored range request, but disable drawing until a
        // compatible mesh is assigned again.
        RenderData.IndexCount = bRangeFits ? GeometryRangeOverrideCount : 0;
        RenderData.FirstIndex = GeometryRangeOverrideFirst;
        RenderData.VertexOffset = GeometryRangeOverrideVertexOffset;
    }
    else
    {
        RenderData.VertexCount = bRangeFits ? GeometryRangeOverrideCount : 0;
        RenderData.FirstVertex = GeometryRangeOverrideFirst;
        RenderData.IndexCount = 0;
        RenderData.FirstIndex = 0;
        RenderData.VertexOffset = 0;
    }
}


void WPrimitiveComponent::OnRegister()
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::OnRegister");
    RenderData.WorldTransform = GetComponentTransform();
    if (RWorld* World = GetRegisteredWorld())
        World->RegisterPrimitiveComponent(*this);
}

void WPrimitiveComponent::OnUnregister()
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::OnUnregister");
    if (RWorld* World = GetRegisteredWorld())
        World->UnregisterPrimitiveComponent(GetUniqueID());
}

void WPrimitiveComponent::SetResolvedMaterial(TSharedPtr<const FMaterial>&& Material)
{
    FThreadContext::CheckGameThread("void WPrimitiveComponent::SetResolvedMaterial");
    RenderData.ResolvedMaterial = eastl::move(Material);
    MarkRenderStateDirty();
}

void WPrimitiveComponent::SetResolvedMaterial(FMaterial&& Material)
{
    TSharedPtr<FMaterial> Snapshot = MakeShared<FMaterial>(eastl::move(Material));
    SetResolvedMaterial(TSharedPtr<const FMaterial>(Snapshot));
}

void WPrimitiveComponent::OnTransformUpdated()
{
    RenderData.WorldTransform = GetComponentTransform();
    MarkRenderTransformDirty();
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
    if (RWorld* World = GetRegisteredWorld())
        World->UpdatePrimitiveComponentTransform(*this);
}
