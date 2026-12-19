#pragma once

#include "RenderCore/RenderState.h"
#include "RHI/RHIDevice.h"

// RenderCore-private translation from backend-neutral descriptions to the
// active RHI vocabulary. Not part of the public RenderCore surface.
namespace RenderCoreStateConversion
{
    inline ERHIVertexElement ToRHI(ERenderVertexElement Element)
    {
        return static_cast<ERHIVertexElement>(Element);
    }

    inline ERHIVertexFormat ToRHI(ERenderVertexFormat Format)
    {
        return static_cast<ERHIVertexFormat>(Format);
    }

    inline ERHICullMode ToRHI(ERenderCullMode Mode)
    {
        return static_cast<ERHICullMode>(Mode);
    }

    inline ERHIDepthCompare ToRHI(ERenderDepthCompare Compare)
    {
        return static_cast<ERHIDepthCompare>(Compare);
    }

    inline ERHIFrontFace ToRHI(ERenderFrontFace Face)
    {
        return static_cast<ERHIFrontFace>(Face);
    }

    inline ERHIPolygonMode ToRHI(ERenderPolygonMode Mode)
    {
        return static_cast<ERHIPolygonMode>(Mode);
    }

    inline ERHIStencilOperation ToRHI(ERenderStencilOperation Operation)
    {
        return static_cast<ERHIStencilOperation>(Operation);
    }

    inline ERHIBlendFactor ToRHI(ERenderBlendFactor Factor)
    {
        return static_cast<ERHIBlendFactor>(Factor);
    }

    inline ERHIBlendOperation ToRHI(ERenderBlendOperation Operation)
    {
        return static_cast<ERHIBlendOperation>(Operation);
    }

    inline ERHIColorWriteMask ToRHI(ERenderColorWriteMask Mask)
    {
        return static_cast<ERHIColorWriteMask>(Mask);
    }

    inline FRHIVertexLayout ToRHI(const FRenderVertexLayout& Layout)
    {
        FRHIVertexLayout Native;
        Native.Stride = Layout.Stride;
        Native.AttributeCount = Layout.AttributeCount;
        for (uint8_t Index = 0; Index < Layout.AttributeCount && Index < FRHIVertexLayout::MaxAttributes; ++Index)
        {
            const FRenderVertexAttribute& Source = Layout.Attributes[Index];
            Native.Attributes[Index] = {
                ToRHI(Source.Element), ToRHI(Source.Format), Source.Offset
            };
        }
        return Native;
    }

    inline FRHIVertexBufferDesc ToRHI(const FRenderVertexBufferDesc& Desc)
    {
        FRHIVertexBufferDesc Native;
        Native.Size = Desc.Size;
        Native.DebugName = Desc.DebugName.IsEmpty() ? nullptr : Desc.DebugName.CStr();
        Native.Layout = ToRHI(Desc.Layout);
        return Native;
    }

    inline FRHIIndexBufferDesc ToRHI(const FRenderIndexBufferDesc& Desc)
    {
        FRHIIndexBufferDesc Native;
        Native.Size = Desc.Size;
        Native.DebugName = Desc.DebugName.IsEmpty() ? nullptr : Desc.DebugName.CStr();
        Native.b32BitIndices = Desc.b32BitIndices;
        return Native;
    }

    inline FRHIStencilFaceState ToRHI(const FRenderStencilFaceState& Face)
    {
        FRHIStencilFaceState Native;
        Native.Compare = ToRHI(Face.Compare);
        Native.StencilFail = ToRHI(Face.StencilFail);
        Native.DepthFail = ToRHI(Face.DepthFail);
        Native.Pass = ToRHI(Face.Pass);
        return Native;
    }

    inline FRHIBlendAttachmentState ToRHI(const FRenderBlendAttachmentState& State)
    {
        FRHIBlendAttachmentState Native;
        Native.bEnabled = State.bEnabled;
        Native.SourceColor = ToRHI(State.SourceColor);
        Native.DestinationColor = ToRHI(State.DestinationColor);
        Native.ColorOperation = ToRHI(State.ColorOperation);
        Native.SourceAlpha = ToRHI(State.SourceAlpha);
        Native.DestinationAlpha = ToRHI(State.DestinationAlpha);
        Native.AlphaOperation = ToRHI(State.AlphaOperation);
        Native.WriteMask = ToRHI(State.WriteMask);
        return Native;
    }

    inline FRHIPipelineState ToRHI(const FRenderPipelineState& State)
    {
        FRHIPipelineState Native;
        Native.CullMode = ToRHI(State.CullMode);
        Native.DepthCompare = ToRHI(State.DepthCompare);
        Native.bDepthTest = State.bDepthTest;
        Native.bDepthWrite = State.bDepthWrite;
        Native.bBlendEnabled = State.bBlendEnabled;
        Native.FrontFace = ToRHI(State.FrontFace);
        Native.PolygonMode = ToRHI(State.PolygonMode);
        Native.bDepthClampEnabled = State.bDepthClampEnabled;
        Native.bDepthBiasEnabled = State.bDepthBiasEnabled;
        Native.DepthBiasConstant = State.DepthBiasConstant;
        Native.DepthBiasSlope = State.DepthBiasSlope;
        Native.DepthBiasClamp = State.DepthBiasClamp;
        Native.bStencilTest = State.bStencilTest;
        Native.StencilReadMask = State.StencilReadMask;
        Native.StencilWriteMask = State.StencilWriteMask;
        Native.FrontStencil = ToRHI(State.FrontStencil);
        Native.BackStencil = ToRHI(State.BackStencil);
        Native.bAlphaToCoverage = State.bAlphaToCoverage;
        Native.SampleCount = State.SampleCount;
        for (const FRenderBlendAttachmentState& BlendState : State.ColorBlendStates)
            Native.ColorBlendStates.Add(ToRHI(BlendState));
        return Native;
    }
}
