#include "RmlUI/RmlUIRenderInterface.h"

#include "Core.h"
#include "RenderCore/RenderDevice.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/ShaderProgramFactory.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace
{
    struct FUIVertex
    {
        float Position[2];
        uint8_t Color[4];
        float UV[2];
    };

    // Keep stage sources separate: the shader provider reflects each stage
    // independently, so fragment-only texture bindings never enter the vertex stage.
    constexpr const char* UIVertexShader = R"(
float2 u_viewSize;
float2 u_translation;
float4x4 u_transform;

struct VertexInput
{
    float2 Position : POSITION;
    float4 Color : COLOR0;
    float2 UV : TEXCOORD0;
};

struct VertexOutput
{
    float4 Position : SV_Position;
    float4 Color : COLOR0;
    float2 UV : TEXCOORD0;
};

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    float4 transformed = mul(u_transform, float4(input.Position, 0.0, 1.0));
    transformed.xy += u_translation;

    float2 ndc;
    ndc.x = (transformed.x / u_viewSize.x) * 2.0 - 1.0;
    ndc.y = 1.0 - (transformed.y / u_viewSize.y) * 2.0;
    output.Position = float4(ndc, 0.0, 1.0);
    output.Color = input.Color;
    output.UV = input.UV;
    return output;
}
)";

    constexpr const char* UIFragmentShader = R"(
Texture2D<float4> u_texture;
SamplerState u_sampler;

struct FragmentInput
{
    float4 Color : COLOR0;
    float2 UV : TEXCOORD0;
};

[shader("fragment")]
float4 PSMain(FragmentInput input) : SV_Target0
{
    float4 textureColor = u_texture.Sample(u_sampler, input.UV);
    return input.Color * textureColor;
}
)";
}

bool FRmlUIRenderInterface::Initialize(
    FRenderDevice& InDevice,
    IShaderProgramFactory& ShaderPrograms)
{
    Shutdown();

    if (!InDevice.IsInitialized())
        return false;

    Device = &InDevice;
    Program = MakeShared<FShaderProgram>();

    FShaderProgramSourceDesc ShaderDesc;
    ShaderDesc.VertexSource = UIVertexShader;
    ShaderDesc.FragmentSource = UIFragmentShader;
    ShaderDesc.VertexEntryPoint = "VSMain";
    ShaderDesc.FragmentEntryPoint = "PSMain";
    ShaderDesc.ShaderSourceIdentity = "SurfaceCore/RmlUiComposition";
    ShaderDesc.DebugName = "SurfaceCoreRmlUI";
    if (!ShaderPrograms.CreateProgram(InDevice, ShaderDesc, *Program))
    {
        TELOS_LOG(LogCore, Error, "[SurfaceCore] Failed to compile the RmlUi composition shader.");
        Shutdown();
        return false;
    }

    ViewSizeBinding = Program->FindUniformBinding("u_viewSize");
    TranslationBinding = Program->FindUniformBinding("u_translation");
    TransformBinding = Program->FindUniformBinding("u_transform");
    TextureBinding = Program->FindTextureBinding("u_texture");
    if (!ViewSizeBinding || !TranslationBinding || !TransformBinding || !TextureBinding)
    {
        TELOS_LOG(LogCore, Error, "[SurfaceCore] RmlUi shader is missing one or more required bindings.");
        Shutdown();
        return false;
    }

    WhiteTexture = MakeShared<FTexture>();
    FTextureDesc WhiteDesc;
    WhiteDesc.Width = 1;
    WhiteDesc.Height = 1;
    WhiteDesc.Format = EPixelFormat::RGBA8;
    const uint8_t WhitePixel[4] = { 255, 255, 255, 255 };
    if (!WhiteTexture->Create(InDevice, WhiteDesc)
        || !WhiteTexture->Update(0, 0, 0, 1, 1, WhitePixel, sizeof(WhitePixel)))
    {
        TELOS_LOG(LogCore, Error, "[SurfaceCore] Failed to create the RmlUi fallback texture.");
        Shutdown();
        return false;
    }

    FRHISamplerDesc Sampler;
    Sampler.MinFilter = ERHIFilter::Linear;
    Sampler.MagFilter = ERHIFilter::Linear;
    Sampler.MipFilter = ERHIFilter::Nearest;
    Sampler.AddressU = ERHIAddressMode::ClampToEdge;
    Sampler.AddressV = ERHIAddressMode::ClampToEdge;
    Sampler.AddressW = ERHIAddressMode::ClampToEdge;
    if (!WhiteTexture->SetSampler(InDevice, Sampler))
    {
        TELOS_LOG(LogCore, Error, "[SurfaceCore] Failed to configure the RmlUi fallback texture sampler.");
        Shutdown();
        return false;
    }

    return true;
}

void FRmlUIRenderInterface::Shutdown()
{
    EndRender();
    Geometries.clear();
    Textures.clear();

    if (WhiteTexture.IsValid())
        WhiteTexture->Destroy();
    WhiteTexture.Reset();

    if (Program.IsValid())
        Program->Destroy();
    Program.Reset();

    ViewSizeBinding = nullptr;
    TranslationBinding = nullptr;
    TransformBinding = nullptr;
    TextureBinding = nullptr;
    Device = nullptr;
    LogicalSize = FIntPoint();
    PhysicalRect = FIntRect();
    bScissorEnabled = false;
    ResourceProvider = nullptr;
    NextGeometryHandle = 1;
    NextTextureHandle = 1;
}

void FRmlUIRenderInterface::SetResourceProvider(IUIResourceProvider* Provider)
{
    ResourceProvider = Provider;
}

bool FRmlUIRenderInterface::BeginRender(const FUIRenderContext& Context)
{
    if (!Device || !Program.IsValid() || !Context.Pass.IsValid()
        || !Context.Pass.IsRecording()
        || Context.LogicalSize.X <= 0 || Context.LogicalSize.Y <= 0
        || Context.PhysicalRect.IsEmpty())
    {
        return false;
    }

    CurrentPass = &Context.Pass;
    LogicalSize = Context.LogicalSize;
    PhysicalRect = Context.PhysicalRect;
    CurrentTransform = Rml::Matrix4f::Identity();
    bScissorEnabled = false;
    if (!CurrentPass->SetScissor(PhysicalRect))
    {
        CurrentPass = nullptr;
        return false;
    }
    return true;
}

void FRmlUIRenderInterface::EndRender()
{
    CurrentPass = nullptr;
    LogicalSize = FIntPoint();
    PhysicalRect = FIntRect();
    bScissorEnabled = false;
}

Rml::CompiledGeometryHandle FRmlUIRenderInterface::CompileGeometry(
    Rml::Span<const Rml::Vertex> Vertices,
    Rml::Span<const int> Indices)
{
    if (!Device || Vertices.empty() || Indices.empty()
        || Vertices.size() > std::numeric_limits<uint32_t>::max() / sizeof(FUIVertex)
        || Indices.size() > std::numeric_limits<uint32_t>::max() / sizeof(uint32_t))
    {
        return 0;
    }

    std::vector<FUIVertex> ConvertedVertices(Vertices.size());
    for (size_t Index = 0; Index < Vertices.size(); ++Index)
    {
        const Rml::Vertex& Source = Vertices[Index];
        FUIVertex& Destination = ConvertedVertices[Index];
        Destination.Position[0] = Source.position.x;
        Destination.Position[1] = Source.position.y;
        Destination.Color[0] = Source.colour.red;
        Destination.Color[1] = Source.colour.green;
        Destination.Color[2] = Source.colour.blue;
        Destination.Color[3] = Source.colour.alpha;
        Destination.UV[0] = Source.tex_coord.x;
        Destination.UV[1] = Source.tex_coord.y;
    }

    bool bUse32BitIndices = Vertices.size() > std::numeric_limits<uint16_t>::max();
    for (size_t Index = 0; Index < Indices.size(); ++Index)
    {
        if (Indices[Index] < 0 || static_cast<size_t>(Indices[Index]) >= Vertices.size())
            return 0;
        if (static_cast<uint32_t>(Indices[Index]) > std::numeric_limits<uint16_t>::max())
            bUse32BitIndices = true;
    }

    std::unique_ptr<FCompiledGeometry> Geometry = std::make_unique<FCompiledGeometry>();
    Geometry->Vertices = MakeShared<FVertexBuffer>();
    Geometry->Indices = MakeShared<FIndexBuffer>();

    FRenderVertexBufferDesc VertexDesc;
    VertexDesc.Size = static_cast<uint32_t>(ConvertedVertices.size() * sizeof(FUIVertex));
    VertexDesc.DebugName = "RmlUiGeometryVertices";
    VertexDesc.Layout.Stride = static_cast<uint16_t>(sizeof(FUIVertex));
    VertexDesc.Layout.AttributeCount = 3;
    VertexDesc.Layout.Attributes[0] = {
        ERenderVertexElement::Position,
        ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FUIVertex, Position))
    };
    VertexDesc.Layout.Attributes[1] = {
        ERenderVertexElement::Color0,
        ERenderVertexFormat::UNorm8x4,
        static_cast<uint16_t>(offsetof(FUIVertex, Color))
    };
    VertexDesc.Layout.Attributes[2] = {
        ERenderVertexElement::TexCoord0,
        ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FUIVertex, UV))
    };

    if (!Geometry->Vertices->Create(*Device, VertexDesc, ConvertedVertices.data()))
        return 0;

    FRenderIndexBufferDesc IndexDesc;
    IndexDesc.DebugName = "RmlUiGeometryIndices";
    IndexDesc.b32BitIndices = bUse32BitIndices;

    if (bUse32BitIndices)
    {
        std::vector<uint32_t> ConvertedIndices;
        ConvertedIndices.reserve(Indices.size());
        for (int Index : Indices)
            ConvertedIndices.push_back(static_cast<uint32_t>(Index));
        IndexDesc.Size = static_cast<uint32_t>(ConvertedIndices.size() * sizeof(uint32_t));
        if (!Geometry->Indices->Create(*Device, IndexDesc, ConvertedIndices.data()))
            return 0;
    }
    else
    {
        std::vector<uint16_t> ConvertedIndices;
        ConvertedIndices.reserve(Indices.size());
        for (int Index : Indices)
            ConvertedIndices.push_back(static_cast<uint16_t>(Index));
        IndexDesc.Size = static_cast<uint32_t>(ConvertedIndices.size() * sizeof(uint16_t));
        if (!Geometry->Indices->Create(*Device, IndexDesc, ConvertedIndices.data()))
            return 0;
    }

    Geometry->IndexCount = static_cast<uint32_t>(Indices.size());
    Rml::CompiledGeometryHandle Handle =
        static_cast<Rml::CompiledGeometryHandle>(NextGeometryHandle++);
    while (Handle == 0 || Geometries.find(Handle) != Geometries.end())
    {
        Handle = static_cast<Rml::CompiledGeometryHandle>(NextGeometryHandle++);
        if (NextGeometryHandle == 0)
            return 0;
    }

    Geometries.emplace(Handle, std::move(Geometry));
    return Handle;
}

void FRmlUIRenderInterface::RenderGeometry(
    Rml::CompiledGeometryHandle GeometryHandle,
    Rml::Vector2f Translation,
    Rml::TextureHandle TextureHandle)
{
    if (!CurrentPass || !Device || !Program.IsValid()
        || !ViewSizeBinding || !TranslationBinding || !TransformBinding || !TextureBinding)
    {
        return;
    }

    const auto GeometryIt = Geometries.find(GeometryHandle);
    if (GeometryIt == Geometries.end() || !GeometryIt->second
        || !GeometryIt->second->Vertices.IsValid()
        || !GeometryIt->second->Indices.IsValid())
    {
        return;
    }

    const bool bHasTexture = TextureHandle != 0;
    TSharedPtr<FTexture> Texture = bHasTexture ? FindTexture(TextureHandle) : WhiteTexture;
    if (!Texture.IsValid())
        return;

    FRenderPipelineState State;
    State.CullMode = ERenderCullMode::None;
    State.bDepthTest = false;
    State.bDepthWrite = false;
    State.bBlendEnabled = true;

    FRenderBlendAttachmentState Blend;
    Blend.bEnabled = true;
    Blend.SourceColor = ERenderBlendFactor::One;
    Blend.DestinationColor = ERenderBlendFactor::OneMinusSourceAlpha;
    Blend.ColorOperation = ERenderBlendOperation::Add;
    Blend.SourceAlpha = ERenderBlendFactor::One;
    Blend.DestinationAlpha = ERenderBlendFactor::OneMinusSourceAlpha;
    Blend.AlphaOperation = ERenderBlendOperation::Add;
    State.ColorBlendStates.Add(Blend);

    CurrentPass->SetPipelineState(State);
    if (!CurrentPass->BindVertexBuffer(GeometryIt->second->Vertices)
        || !CurrentPass->BindIndexBuffer(GeometryIt->second->Indices)
        || !CurrentPass->BindProgram(Program)
        || !CurrentPass->BindTexture(0, *TextureBinding, Texture)
        || !CurrentPass->BeginDrawUniforms())
    {
        return;
    }

    const float ViewSize[2] = {
        static_cast<float>(LogicalSize.X),
        static_cast<float>(LogicalSize.Y)
    };
    const float Offset[2] = { Translation.x, Translation.y };

    if (!CurrentPass->SetUniform(*ViewSizeBinding, ViewSize)
        || !CurrentPass->SetUniform(*TranslationBinding, Offset)
        || !CurrentPass->SetUniform(*TransformBinding, CurrentTransform.data()))
    {
        return;
    }

    CurrentPass->DrawIndexed(GeometryIt->second->IndexCount);
}

void FRmlUIRenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle Geometry)
{
    Geometries.erase(Geometry);
}

Rml::TextureHandle FRmlUIRenderInterface::LoadTexture(
    Rml::Vector2i& Dimensions,
    const Rml::String& Source)
{
    if (!ResourceProvider)
        return 0;

    FUITextureData Data;
    if (!ResourceProvider->LoadTexture(FString(Source.c_str()), Data)
        || Data.Size.X <= 0 || Data.Size.Y <= 0)
    {
        return 0;
    }

    const uint64_t ExpectedSize =
        static_cast<uint64_t>(Data.Size.X) * static_cast<uint64_t>(Data.Size.Y) * 4u;
    if (ExpectedSize != static_cast<uint64_t>(Data.Pixels.Num()))
        return 0;

    const Rml::TextureHandle Handle = CreateTexture(
        Data.Pixels.GetData(),
        static_cast<uint32_t>(Data.Size.X),
        static_cast<uint32_t>(Data.Size.Y),
        ExpectedSize);
    if (Handle)
        Dimensions = Rml::Vector2i(Data.Size.X, Data.Size.Y);
    return Handle;
}

Rml::TextureHandle FRmlUIRenderInterface::GenerateTexture(
    Rml::Span<const Rml::byte> Source,
    Rml::Vector2i SourceDimensions)
{
    if (SourceDimensions.x <= 0 || SourceDimensions.y <= 0)
        return 0;

    const uint64_t ExpectedSize =
        static_cast<uint64_t>(SourceDimensions.x)
        * static_cast<uint64_t>(SourceDimensions.y) * 4u;
    if (ExpectedSize != Source.size())
        return 0;

    return CreateTexture(
        Source.data(),
        static_cast<uint32_t>(SourceDimensions.x),
        static_cast<uint32_t>(SourceDimensions.y),
        ExpectedSize);
}

Rml::TextureHandle FRmlUIRenderInterface::CreateTexture(
    const uint8_t* Pixels,
    uint32_t Width,
    uint32_t Height,
    uint64_t DataSize)
{
    if (!Device || !Pixels || Width == 0 || Height == 0
        || Width > std::numeric_limits<uint16_t>::max()
        || Height > std::numeric_limits<uint16_t>::max()
        || DataSize > std::numeric_limits<uint32_t>::max()
        || DataSize != static_cast<uint64_t>(Width) * Height * 4u)
    {
        return 0;
    }

    TSharedPtr<FTexture> Texture = MakeShared<FTexture>();
    FTextureDesc Desc;
    Desc.Width = Width;
    Desc.Height = Height;
    Desc.Format = EPixelFormat::RGBA8;
    if (!Texture->Create(*Device, Desc)
        || !Texture->Update(
            0, 0, 0,
            static_cast<uint16_t>(Width),
            static_cast<uint16_t>(Height),
            Pixels,
            static_cast<uint32_t>(DataSize)))
    {
        return 0;
    }

    FRHISamplerDesc Sampler;
    Sampler.MinFilter = ERHIFilter::Linear;
    Sampler.MagFilter = ERHIFilter::Linear;
    Sampler.MipFilter = ERHIFilter::Nearest;
    Sampler.AddressU = ERHIAddressMode::ClampToEdge;
    Sampler.AddressV = ERHIAddressMode::ClampToEdge;
    Sampler.AddressW = ERHIAddressMode::ClampToEdge;
    if (!Texture->SetSampler(*Device, Sampler))
        return 0;

    Rml::TextureHandle Handle = static_cast<Rml::TextureHandle>(NextTextureHandle++);
    while (Handle == 0 || Textures.find(Handle) != Textures.end())
    {
        Handle = static_cast<Rml::TextureHandle>(NextTextureHandle++);
        if (NextTextureHandle == 0)
            return 0;
    }
    Textures.emplace(Handle, Texture);
    return Handle;
}

TSharedPtr<FTexture> FRmlUIRenderInterface::FindTexture(Rml::TextureHandle Handle) const
{
    const auto It = Textures.find(Handle);
    return It != Textures.end() ? It->second : TSharedPtr<FTexture>();
}

void FRmlUIRenderInterface::ReleaseTexture(Rml::TextureHandle Texture)
{
    Textures.erase(Texture);
}

void FRmlUIRenderInterface::EnableScissorRegion(bool Enable)
{
    bScissorEnabled = Enable;
    if (CurrentPass && !Enable)
        ApplyScissor(PhysicalRect);
}

void FRmlUIRenderInterface::SetScissorRegion(Rml::Rectanglei Region)
{
    if (!CurrentPass || !bScissorEnabled || LogicalSize.X <= 0 || LogicalSize.Y <= 0)
        return;

    const float ScaleX = static_cast<float>(PhysicalRect.Width()) / LogicalSize.X;
    const float ScaleY = static_cast<float>(PhysicalRect.Height()) / LogicalSize.Y;
    FIntRect Scissor(
        PhysicalRect.Min.X + static_cast<int32_t>(std::floor(Region.Left() * ScaleX)),
        PhysicalRect.Min.Y + static_cast<int32_t>(std::floor(Region.Top() * ScaleY)),
        PhysicalRect.Min.X + static_cast<int32_t>(std::ceil(Region.Right() * ScaleX)),
        PhysicalRect.Min.Y + static_cast<int32_t>(std::ceil(Region.Bottom() * ScaleY)));

    Scissor.Min.X = std::max(Scissor.Min.X, PhysicalRect.Min.X);
    Scissor.Min.Y = std::max(Scissor.Min.Y, PhysicalRect.Min.Y);
    Scissor.Max.X = std::min(Scissor.Max.X, PhysicalRect.Max.X);
    Scissor.Max.Y = std::min(Scissor.Max.Y, PhysicalRect.Max.Y);
    if (Scissor.Max.X < Scissor.Min.X)
        Scissor.Max.X = Scissor.Min.X;
    if (Scissor.Max.Y < Scissor.Min.Y)
        Scissor.Max.Y = Scissor.Min.Y;

    ApplyScissor(Scissor);
}

void FRmlUIRenderInterface::SetTransform(const Rml::Matrix4f* Transform)
{
    CurrentTransform = Transform ? *Transform : Rml::Matrix4f::Identity();
}

void FRmlUIRenderInterface::ApplyScissor(const FIntRect& Rect)
{
    if (CurrentPass)
        CurrentPass->SetScissor(Rect);
}
