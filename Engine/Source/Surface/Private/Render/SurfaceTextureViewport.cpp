#include "Render/SurfaceTextureViewport.h"

#include "Core.h"

#include <cstddef>

namespace
{
    struct FSurfaceTextureVertex
    {
        float Position[2];
        float UV[2];
    };

    constexpr const char* SurfaceTextureShader = R"(
Texture2D<float4> u_sceneTexture;
SamplerState u_sceneSampler;

struct VertexInput
{
    float2 Position : POSITION;
    float2 UV : TEXCOORD0;
};

struct VertexOutput
{
    float4 Position : SV_Position;
    float2 UV : TEXCOORD0;
};

struct FragmentInput
{
    float2 UV : TEXCOORD0;
};

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    output.Position = float4(input.Position, 0.0, 1.0);
    output.UV = input.UV;
    return output;
}

[shader("fragment")]
float4 PSMain(FragmentInput input) : SV_Target0
{
    return u_sceneTexture.Sample(u_sceneSampler, input.UV);
}
)";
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
    const FSurfaceViewportDefinition& InDefinition)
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
    ShaderDesc.VertexSource = SurfaceTextureShader;
    ShaderDesc.FragmentSource = SurfaceTextureShader;
    ShaderDesc.VertexEntryPoint = "VSMain";
    ShaderDesc.FragmentEntryPoint = "PSMain";
    ShaderDesc.DebugName = "SurfaceTextureComposite";
    if (!ShaderPrograms.CreateProgram(Device, ShaderDesc, Program))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create the scene-texture composition shader.");
        Destroy();
        return false;
    }

    for (const FShaderProgramParameter& Parameter : Program.GetParameters())
    {
        if (Parameter.Kind != ERenderShaderParameterKind::Texture
            && Parameter.Kind != ERenderShaderParameterKind::Sampler)
        {
            continue;
        }

        TextureBinding = Program.FindTextureBinding(Parameter.Name.CStr());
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

    if (!CreateQuad(InTexture.GetDesc().Width, InTexture.GetDesc().Height))
    {
        TELOS_LOG(LogCore, Error, "[Surface] Failed to create the scene-texture composition geometry.");
        Destroy();
        return false;
    }

    return true;
}

void FSurfaceTextureViewport::Destroy()
{
    Pass.Reset();
    Quad.Destroy();
    Program.Destroy();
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

    Pass->Begin(*Target, Definition.Rect, false);

    FRenderPipelineState PipelineState;
    PipelineState.CullMode = ERenderCullMode::None;
    PipelineState.bDepthTest = false;
    PipelineState.bDepthWrite = false;
    PipelineState.bBlendEnabled = false;

    Pass->SetPipelineState(PipelineState);
    Pass->BindVertexBuffer(Quad);
    Pass->BindProgram(Program);
    Pass->BindTexture(0, *TextureBinding, *Texture);
    Pass->Draw(6);
    Pass->End();
}

bool FSurfaceTextureViewport::IsViewportValid() const
{
    return Target && Target->IsValid() && Target->IsWindowTarget()
        && Texture && Texture->IsValid()
        && Pass.IsValid() && Quad.IsValid() && Program.IsValid()
        && TextureBinding && !Definition.Rect.IsEmpty();
}

void FSurfaceTextureViewport::OnSurfaceResized(const FIntPoint& NewSurfaceSize)
{
    if (NewSurfaceSize.X <= 0 || NewSurfaceSize.Y <= 0)
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.bFillSurface)
        Definition.Rect = FIntRect(0, 0, NewSurfaceSize.X, NewSurfaceSize.Y);
    else
        ClampRectToTarget();

    if (Texture && Device
        && !CreateQuad(static_cast<uint32_t>(NewSurfaceSize.X), static_cast<uint32_t>(NewSurfaceSize.Y)))
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Failed to resize scene-texture composition geometry.");
    }
}

bool FSurfaceTextureViewport::CreateQuad(uint32_t TextureWidth, uint32_t TextureHeight)
{
    if (!Device || !Device->IsInitialized() || !Texture || !TextureWidth || !TextureHeight
        || Definition.Rect.IsEmpty())
    {
        return false;
    }

    const float U0 = static_cast<float>(Definition.Rect.Min.X) / static_cast<float>(TextureWidth);
    const float V0 = static_cast<float>(Definition.Rect.Min.Y) / static_cast<float>(TextureHeight);
    const float U1 = static_cast<float>(Definition.Rect.Max.X) / static_cast<float>(TextureWidth);
    const float V1 = static_cast<float>(Definition.Rect.Max.Y) / static_cast<float>(TextureHeight);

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

    return Quad.Create(*Device, VertexDesc, Vertices);
}

void FSurfaceTextureViewport::ClampRectToTarget()
{
    if (!Target)
    {
        Definition.Rect = FIntRect();
        return;
    }

    const FIntRect TargetRect = Target->GetRect();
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
