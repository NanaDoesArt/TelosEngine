#include "Render/SurfaceTextureViewport.h"

#include "Config/ConfigSystem.h"
#include "Core.h"
#include "Misc/Paths.h"

#include <cstddef>

namespace
{
    struct FSurfaceTextureVertex
    {
        float Position[2];
        float UV[2];
    };
}

FSurfaceTextureViewport::~FSurfaceTextureViewport()
{
    Destroy();
}

bool FSurfaceTextureViewport::Create(
    FRenderTargetResource& InTarget,
    FTexture& InTexture,
    FRenderDevice& Device,
    IShaderProgramFactory& ShaderPrograms,
    const FSurfaceViewportDefinition& InDefinition,
    ERenderUpscalingFilter UpscalingFilter)
{
    Destroy();

    if (!InTarget.IsValid() || !InTarget.IsWindowTarget()
        || !Device.IsInitialized() || !InTexture.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] A texture viewport requires a valid window target, render device, and texture.");
        return false;
    }

    Target = &InTarget;
    Texture = &InTexture;
    this->Device = &Device;
    Definition = InDefinition;

    // Clamp prevents linear filtering at v=0 from wrapping to the final row.
    FRHISamplerDesc SamplerDesc;
    // FXAA operates on the linearly sampled scene image; Nearest preserves
    // point sampling, while Bilinear and FXAA both use linear filtering.
    const ERHIFilter Filter = UpscalingFilter == ERenderUpscalingFilter::Nearest
        ? ERHIFilter::Nearest : ERHIFilter::Linear;
    SamplerDesc.MinFilter = Filter;
    SamplerDesc.MagFilter = Filter;
    SamplerDesc.MipFilter = ERHIFilter::Nearest;
    SamplerDesc.AddressU = ERHIAddressMode::ClampToEdge;
    SamplerDesc.AddressV = ERHIAddressMode::ClampToEdge;
    SamplerDesc.AddressW = ERHIAddressMode::ClampToEdge;
    if (!InTexture.SetSampler(Device, SamplerDesc))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to configure the scene-texture sampler.");
        Destroy();
        return false;
    }

    if (Definition.Rect.IsEmpty())
        Definition.Rect = Target->GetRect();
    else
        ClampRectToTarget();

    Pass = Target->CreatePass(Definition.DebugName.CStr());
    if (!Pass.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create a texture viewport pass.");
        Destroy();
        return false;
    }

    FShaderProgramSourceDesc ShaderDesc;
    const FString EngineDirectory = FConfigSystem::Get().GetEngineDirectory();
    if (!EngineDirectory.IsEmpty())
    {
        const FString ShaderDirectory = FPaths::Combine(
            FPaths::Combine(EngineDirectory, FString("Content")),
            FString("Shaders"));
        const FString ShaderPath = FPaths::Combine(
            ShaderDirectory, FString("Surface/SurfaceTextureComposite.slang"));
        ShaderDesc.VertexSourcePath = ShaderPath;
        ShaderDesc.FragmentSourcePath = ShaderPath;
        ShaderDesc.WorkingDirectory = EngineDirectory;
        ShaderDesc.IncludeDirectories.Add(ShaderDirectory);
    }
    ShaderDesc.ShaderSourceIdentity = "Engine/Surface/SurfaceTextureComposite.slang";
    ShaderDesc.VertexEntryPoint = "VSMain";
    ShaderDesc.FragmentEntryPoint = UpscalingFilter == ERenderUpscalingFilter::FXAA
        ? FString("PSMainFXAA") : FString("PSMain");
    ShaderDesc.DebugName = "SurfaceTextureComposite";
    DrawItem.Program = MakeShared<FShaderProgram>();
    if (!ShaderPrograms.CreateProgram(Device, ShaderDesc, *DrawItem.Program))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create the scene-texture composition shader.");
        Destroy();
        return false;
    }

    for (const FShaderProgramParameter& Parameter : DrawItem.Program->GetParameters())
    {
        if (Parameter.Kind != ERenderShaderParameterKind::Texture
            && Parameter.Kind != ERenderShaderParameterKind::Sampler)
        {
            continue;
        }

        TextureBinding = DrawItem.Program->FindTextureBinding(Parameter.Name.CStr());
        if (TextureBinding)
            break;
    }

    if (!TextureBinding)
    {
        TELOS_LOG(LogCore, Error,
            "[Surface] The scene-texture shader did not expose a sampled texture binding.");
        Destroy();
        return false;
    }

    FRenderPipelineState MaterialPipelineState;
    MaterialPipelineState.CullMode = ERenderCullMode::None;
    MaterialPipelineState.bDepthTest = false;
    MaterialPipelineState.bDepthWrite = false;
    MaterialPipelineState.bBlendEnabled = false;
    DrawItem.PipelineState = MaterialPipelineState;

    if (!CreateQuad(InTexture.GetDesc().Width, InTexture.GetDesc().Height))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create the scene-texture composition geometry.");
        Destroy();
        return false;
    }

    DrawItem.VertexBuffer = Quad;
    DrawItem.VertexCount = 6;
    FDrawTextureBinding& TextureDrawBinding = DrawItem.TextureBindings.Emplace();
    TextureDrawBinding.Stage = 0;
    TextureDrawBinding.SamplerUniform = *TextureBinding;
    TextureDrawBinding.BorrowedTexture = &InTexture;

    return true;
}

bool FSurfaceTextureViewport::OnSurfaceInput(
    const FApplicationEvent& Event,
    const FIntPoint& LocalPoint)
{
    if (!IsViewportValid() || !OnInput.IsBound())
        return false;

    OnInput.Broadcast(Event, LocalPoint);
    return true;
}

void FSurfaceTextureViewport::Destroy()
{
    DrawList.Clear();
    EmitState.Reset();
    Pass.Reset();

    DrawItem.TextureBindings.Empty();
    DrawItem.VertexBuffer.Reset();
    if (DrawItem.Program.IsValid())
        DrawItem.Program->Destroy();
    DrawItem.Program.Reset();
    if (Quad.IsValid())
        Quad->Destroy();
    Quad.Reset();

    TextureBinding = nullptr;
    Texture = nullptr;
    Target = nullptr;
    Device = nullptr;
    Definition.Rect = FIntRect();
}

void FSurfaceTextureViewport::Render(FSurfaceRenderContext& Context)
{
    if (!IsViewportValid() || &Context.Target != Target)
        return;

    if (!Pass->Begin(*Target, GetPresentationRect(), false))
    {
        TELOS_LOG(LogCore, Warning, "[Surface] Failed to begin the scene-texture composition pass.");
        return;
    }

    DrawList.Clear();
    FDrawPacket& Packet = DrawList.AddPacket();
    if (DrawItem.BuildDrawPacket(*DrawItem.Program, Packet, DrawItem.Program))
    {
        DrawList.Emit(*Pass, EmitState);
    }
    else
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Failed to prepare the scene-texture composition draw packet.");
    }
    DrawList.Clear();
    EmitState.Reset();
    if (!Pass->End(Context.bIsFinalLayer))
        TELOS_LOG(LogCore, Warning, "[Surface] Failed to end the scene-texture composition pass.");
}

bool FSurfaceTextureViewport::AddToRenderGraph(
    FRDGBuilder& Graph,
    FSurfaceRenderContext& Context,
    FRDGTextureRef Output,
    bool bFinalLayer,
    bool bClearBeforeDraw)
{
    if (!IsViewportValid() || &Context.Target != Target || !Output || !Texture)
        return false;

    FRDGTextureRef Source = Graph.RegisterExternalTexture(
        *Texture, ERHIResourceState::ShaderResource);
    if (!Source)
        return false;

    const FIntRect PresentationRect = GetPresentationRect();
    FRDGPassDesc PassDesc;
    PassDesc.Name = Definition.DebugName;
    PassDesc.Type = ERDGPassType::Graphics;

    FRDGTextureAccess& OutputAccess = PassDesc.Textures.Emplace();
    OutputAccess.Texture = Output;
    // A later layer loads the existing window contents, so declare the
    // read-modify-write dependency explicitly. A clearing first layer is write-only.
    OutputAccess.Access = bClearBeforeDraw
        ? ERDGResourceAccess::Write : ERDGResourceAccess::ReadWrite;
    OutputAccess.State = ERHIResourceState::ShaderResource;

    FRDGTextureAccess& SourceAccess = PassDesc.Textures.Emplace();
    SourceAccess.Texture = Source;
    SourceAccess.Access = ERDGResourceAccess::Read;
    SourceAccess.State = ERHIResourceState::ShaderResource;

    PassDesc.Execute.BindLambda(
        [this, Output, PresentationRect, bFinalLayer, bClearBeforeDraw, &Context]
        (FRDGPassContext& PassContext)
        {
            FRenderTargetResource* RenderTarget = PassContext.GetRenderTargetResource(Output);
            if (!RenderTarget || !RenderTarget->GetPrimaryPass())
                return false;

            DrawList.Clear();
            FDrawPacket& Packet = DrawList.AddPacket();
            if (!DrawItem.BuildDrawPacket(*DrawItem.Program, Packet, DrawItem.Program))
            {
                DrawList.Clear();
                return false;
            }
            if (!DrawList.PrepareForPass(*RenderTarget->GetPrimaryPass()))
            {
                DrawList.Clear();
                return false;
            }

            RenderTarget->GetPrimaryPass()->SetClearColor(Context.BackgroundColor);
            FRenderPass* ActivePass = PassContext.BeginRenderPass(
                Output, PresentationRect, bClearBeforeDraw);
            if (!ActivePass)
            {
                DrawList.Clear();
                return false;
            }

            DrawList.Emit(*ActivePass, EmitState);
            DrawList.Clear();
            EmitState.Reset();
            return PassContext.EndRenderPass(bFinalLayer);
        });

    return Graph.AddPass(PassDesc);
}

bool FSurfaceTextureViewport::CoversSurfaceOpaque(const FSurfaceRenderContext& Context) const
{
    if (!Definition.bFillSurface || !IsViewportValid() || !Target
        || &Context.Target != Target)
    {
        return false;
    }

    // Render() uses bBlendEnabled=false, so coverage is opaque regardless of
    // sampled alpha. Verify the mapped viewport really reaches every target edge.
    const FIntRect PresentationRect = GetPresentationRect();
    const FIntRect TargetRect = Target->GetRect();
    return PresentationRect.Min.X <= TargetRect.Min.X
        && PresentationRect.Min.Y <= TargetRect.Min.Y
        && PresentationRect.Max.X >= TargetRect.Max.X
        && PresentationRect.Max.Y >= TargetRect.Max.Y;
}

bool FSurfaceTextureViewport::IsViewportValid() const
{
    return Target && Target->IsValid() && Target->IsWindowTarget()
        && Texture && Texture->IsValid()
        && Pass.IsValid() && Quad.IsValid() && Quad->IsValid()
        && DrawItem.Program.IsValid() && DrawItem.Program->IsValid()
        && TextureBinding && !Definition.Rect.IsEmpty();
}

void FSurfaceTextureViewport::OnSurfaceResized(const FSurfaceCoordinateSpace& CoordinateSpace)
{
    const FIntPoint& NewSurfaceSize = CoordinateSpace.LogicalSize;
    if (!CoordinateSpace.IsValid())
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.bFillSurface && Texture)
        Definition.Rect = FIntRect(0, 0,
            static_cast<int32_t>(Texture->GetDesc().Width),
            static_cast<int32_t>(Texture->GetDesc().Height));
    else
        ClampRectToTarget();

    if (Texture && Device
        && !CreateQuad(static_cast<uint32_t>(NewSurfaceSize.X), static_cast<uint32_t>(NewSurfaceSize.Y)))
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Failed to resize scene-texture composition geometry.");
    }
}

FIntRect FSurfaceTextureViewport::GetPresentationRect() const
{
    if (!Target || !Texture || !Texture->GetDesc().Width || !Texture->GetDesc().Height)
        return FIntRect();

    const float ScaleX = static_cast<float>(Target->GetWidth())
        / static_cast<float>(Texture->GetDesc().Width);
    const float ScaleY = static_cast<float>(Target->GetHeight())
        / static_cast<float>(Texture->GetDesc().Height);
    return FIntRect(
        static_cast<int32_t>(Definition.Rect.Min.X * ScaleX),
        static_cast<int32_t>(Definition.Rect.Min.Y * ScaleY),
        static_cast<int32_t>(Definition.Rect.Max.X * ScaleX),
        static_cast<int32_t>(Definition.Rect.Max.Y * ScaleY));
}

bool FSurfaceTextureViewport::CreateQuad(uint32_t TextureWidth, uint32_t TextureHeight)
{
    if (!Device || !Device->IsInitialized() || !Texture || !TextureWidth || !TextureHeight
        || Definition.Rect.IsEmpty())
    {
        return false;
    }

    // The target rectangle controls where the quad is drawn. The scene texture
    // itself always spans its complete UV range, even when its resolution differs
    // from the window's framebuffer size.
    (void)TextureWidth;
    (void)TextureHeight;
    constexpr float U0 = 0.0f;
    constexpr float V0 = 0.0f;
    constexpr float U1 = 1.0f;
    constexpr float V1 = 1.0f;

    const FSurfaceTextureVertex Vertices[] =
    {
        {{ -1.0f,  1.0f }, { U0, V0 }},
        {{  1.0f,  1.0f }, { U1, V0 }},
        {{  1.0f, -1.0f }, { U1, V1 }},
        {{ -1.0f,  1.0f }, { U0, V0 }},
        {{  1.0f, -1.0f }, { U1, V1 }},
        {{ -1.0f, -1.0f }, { U0, V1 }}
    };

    FRenderVertexBufferDesc VertexDesc;
    VertexDesc.Size = static_cast<uint32_t>(sizeof(Vertices));
    VertexDesc.DebugName = "SurfaceTextureQuad";
    VertexDesc.Layout.Stride = static_cast<uint16_t>(sizeof(FSurfaceTextureVertex));
    VertexDesc.Layout.AttributeCount = 2;
    VertexDesc.Layout.Attributes[0] = {
        ERenderVertexElement::Position, ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FSurfaceTextureVertex, Position))
    };
    VertexDesc.Layout.Attributes[1] = {
        ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FSurfaceTextureVertex, UV))
    };

    if (!Quad.IsValid())
        Quad = MakeShared<FVertexBuffer>();
    return Quad->Create(*Device, VertexDesc, Vertices);
}

void FSurfaceTextureViewport::ClampRectToTarget()
{
    if (!Texture)
    {
        Definition.Rect = FIntRect();
        return;
    }

    const FIntRect TargetRect(0, 0,
        static_cast<int32_t>(Texture->GetDesc().Width),
        static_cast<int32_t>(Texture->GetDesc().Height));
    if (Definition.Rect.Min.X >= TargetRect.Max.X
        || Definition.Rect.Min.Y >= TargetRect.Max.Y)
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.Rect.Min.X < TargetRect.Min.X)
        Definition.Rect.Min.X = TargetRect.Min.X;
    if (Definition.Rect.Min.Y < TargetRect.Min.Y)
        Definition.Rect.Min.Y = TargetRect.Min.Y;
    if (Definition.Rect.Max.X > TargetRect.Max.X)
        Definition.Rect.Max.X = TargetRect.Max.X;
    if (Definition.Rect.Max.Y > TargetRect.Max.Y)
        Definition.Rect.Max.Y = TargetRect.Max.Y;

    if (Definition.Rect.Min.X >= Definition.Rect.Max.X
        || Definition.Rect.Min.Y >= Definition.Rect.Max.Y)
    {
        Definition.Rect = FIntRect();
    }
}
