#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/DrawPacket.h"
#include "RenderCore/Material.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

// A renderer-agnostic renderable item. It describes geometry, shader program
// and pipeline state without owning any view, render target or scene policy.
// Higher layers wrap it with their own uniforms, bounds policy or sorting.
struct RenderCore_API FDrawItem
{
    TSharedPtr<FVertexBuffer> VertexBuffer;
    TSharedPtr<FIndexBuffer> IndexBuffer;
    TSharedPtr<FShaderProgram> Program;
    // Immutable renderer-independent material snapshot. Multiple scene primitives
    // can share the same resolved asset state without copying its arrays/descriptors.
    TSharedPtr<const FMaterial> Material;

    // Optional source description used by a drawing layer to build and cache
    // a program when Program is null.
    TSharedPtr<const FShaderProgramSourceDesc> ShaderSource;

    FRenderPipelineState PipelineState;
    TArray<FDrawTextureBinding> TextureBindings;
    FTransform3f Transform;

    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    uint32_t FirstVertex = 0;
    uint32_t FirstIndex = 0;
    // Signed base-vertex adjustment applied to every index in the draw.
    int32_t VertexOffset = 0;

    float BoundsCenter[3] = { 0.0f, 0.0f, 0.0f };
    float BoundsRadius = 0.0f;
    bool bHasBounds = false;
    bool bVisible = true;

    // Builds the common geometry/material portion of a resolved draw packet.
    // OutPacket must be empty or reset before the call; it remains empty on failure.
    // View-, transform- and renderer-specific uniforms remain the caller's responsibility.
    // ProgramOwner may be empty when the resolved program is otherwise guaranteed to
    // outlive packet emission. When supplied, the packet transfers it to the render
    // pass so the program remains alive through the frame fence.
    bool BuildDrawPacket(
        FShaderProgram& ResolvedProgram,
        FDrawPacket& OutPacket,
        const TSharedPtr<FShaderProgram>& ProgramOwner) const;

    bool IsRenderable() const;
    bool HasSameResourceBindings(const FDrawItem& Other) const;
};
