#include "SurfaceRenderer.h"
#include "Rendering/SurfaceRenderer.h"

#include "Async/ThreadContext.h"
#include "Core.h"
#include "Config/ConfigSystem.h"
#include "Misc/Paths.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderDevice.h"
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "RenderCore/Texture.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <memory>

class FSurfaceRenderer : public ISurfaceRenderer
{
public:
    FSurfaceRenderer(FRenderDevice& InDevice, IShaderProgramFactory& InShaderPrograms)
        : Device(&InDevice), ShaderPrograms(&InShaderPrograms)
    {
    }

    ~FSurfaceRenderer() override
    {
        Shutdown();
    }

    bool Initialize()
    {
        if (!FThreadContext::CheckRenderThread("FSurfaceRenderer::Initialize"))
            return false;
        if (!Device || !Device->IsInitialized() || !ShaderPrograms)
            return false;

        const FString EngineDirectory = FConfigSystem::Get().GetEngineDirectory();
        if (EngineDirectory.IsEmpty())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] The Engine content directory is unavailable.");
            return false;
        }

        const FString ShaderDirectory = FPaths::Combine(
            FPaths::Combine(EngineDirectory, FString("Content")),
            FString("Shaders"));
        const FString ShaderPath = FPaths::Combine(
            ShaderDirectory, FString("Surface/DrawList.slang"));

        Program = MakeShared<FShaderProgram>();
        FShaderProgramSourceDesc ShaderDesc;
        ShaderDesc.VertexSourcePath = ShaderPath;
        ShaderDesc.FragmentSourcePath = ShaderPath;
        ShaderDesc.VertexEntryPoint = "VSMain";
        ShaderDesc.FragmentEntryPoint = "PSMain";
        ShaderDesc.ShaderSourceIdentity = "Engine/Surface/DrawList.slang";
        ShaderDesc.WorkingDirectory = EngineDirectory;
        ShaderDesc.IncludeDirectories.Add(ShaderDirectory);
        ShaderDesc.DebugName = "SurfaceDrawList";
        if (!ShaderPrograms->CreateProgram(*Device, ShaderDesc, *Program))
        {
            TELOS_LOG(LogCore, Error, "[SurfaceRenderer] Failed to compile the Surface draw-list shader.");
            Shutdown();
            return false;
        }

        ViewSizeBinding = Program->FindUniformBinding("u_viewSize");
        TranslationBinding = Program->FindUniformBinding("u_translation");
        TransformBinding = Program->FindUniformBinding("u_transform");
        TextureBinding = Program->FindTextureBinding("u_texture");
        if (!ViewSizeBinding || !TranslationBinding || !TransformBinding || !TextureBinding)
        {
            TELOS_LOG(LogCore, Error, "[SurfaceRenderer] The draw-list shader is missing required bindings.");
            Shutdown();
            return false;
        }

        WhiteTexture = MakeShared<FTexture>();
        FTextureDesc TextureDesc;
        TextureDesc.Width = 1;
        TextureDesc.Height = 1;
        TextureDesc.Format = EPixelFormat::RGBA8;
        const uint8_t WhitePixel[4] = { 255, 255, 255, 255 };
        if (!WhiteTexture->Create(*Device, TextureDesc)
            || !WhiteTexture->Update(0, 0, 0, 1, 1, WhitePixel, sizeof(WhitePixel)))
        {
            TELOS_LOG(LogCore, Error, "[SurfaceRenderer] Failed to create the fallback white texture.");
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
        if (!WhiteTexture->SetSampler(*Device, Sampler))
        {
            TELOS_LOG(LogCore, Error, "[SurfaceRenderer] Failed to configure the fallback texture sampler.");
            Shutdown();
            return false;
        }

        bInitialized = true;
        return true;
    }

    bool IsInitialized() const override
    {
        return bInitialized && Device && Device->IsInitialized()
            && Program.IsValid() && WhiteTexture.IsValid();
    }

    bool Render(
        const FSurfaceDrawList& DrawList,
        const FSurfaceRendererContext& Context) override
    {
        if (!FThreadContext::CheckRenderThread("FSurfaceRenderer::Render"))
            return false;
        FRenderPass* Pass = static_cast<FRenderPass*>(Context.NativeCommandContext);
        const FIntPoint& LogicalSize = Context.LogicalSize;
        const FIntRect& PhysicalRect = Context.PhysicalRect;
        if (!IsInitialized() || !Pass || !Pass->IsValid() || !Pass->IsRecording()
            || LogicalSize.X <= 0 || LogicalSize.Y <= 0 || PhysicalRect.IsEmpty())
        {
            return false;
        }

        ReleaseCachedResources(DrawList);

        for (const FSurfaceGeometry& Geometry : DrawList.Geometries)
            if (!EnsureGeometry(Geometry))
                return false;
        for (const FSurfaceTextureResource& Texture : DrawList.Textures)
            if (!EnsureTexture(Texture))
                return false;

        if (!Pass->SetScissor(PhysicalRect))
            return false;

        FRenderPipelineState PipelineState;
        PipelineState.CullMode = ERenderCullMode::None;
        PipelineState.bDepthTest = false;
        PipelineState.bDepthWrite = false;
        PipelineState.bBlendEnabled = true;

        FRenderBlendAttachmentState Blend;
        Blend.bEnabled = true;
        Blend.SourceColor = ERenderBlendFactor::One;
        Blend.DestinationColor = ERenderBlendFactor::OneMinusSourceAlpha;
        Blend.ColorOperation = ERenderBlendOperation::Add;
        Blend.SourceAlpha = ERenderBlendFactor::One;
        Blend.DestinationAlpha = ERenderBlendFactor::OneMinusSourceAlpha;
        Blend.AlphaOperation = ERenderBlendOperation::Add;
        PipelineState.ColorBlendStates.Add(Blend);
        Pass->SetPipelineState(PipelineState);

        const float ViewSize[2] = {
            static_cast<float>(LogicalSize.X),
            static_cast<float>(LogicalSize.Y)
        };
        const float ScaleX = static_cast<float>(PhysicalRect.Width()) / LogicalSize.X;
        const float ScaleY = static_cast<float>(PhysicalRect.Height()) / LogicalSize.Y;

        for (const FSurfaceDrawCommand& Command : DrawList.Commands)
        {
            const auto GeometryIt = Geometries.find(Command.Geometry);
            if (GeometryIt == Geometries.end() || !GeometryIt->second)
            {
                TELOS_LOG(LogCore, Error,
                    "[SurfaceRenderer] Draw command references missing geometry handle {}.",
                    Command.Geometry);
                return false;
            }

            TSharedPtr<FTexture> Texture = WhiteTexture;
            if (Command.Texture != 0)
            {
                const auto TextureIt = Textures.find(Command.Texture);
                if (TextureIt == Textures.end() || !TextureIt->second)
                {
                    TELOS_LOG(LogCore, Error,
                        "[SurfaceRenderer] Draw command references missing texture handle {}.",
                        Command.Texture);
                    return false;
                }
                Texture = TextureIt->second;
            }

            FIntRect Scissor = PhysicalRect;
            if (Command.bScissorEnabled)
            {
                Scissor = FIntRect(
                    PhysicalRect.Min.X + static_cast<int32_t>(std::floor(Command.ScissorRect.Min.X * ScaleX)),
                    PhysicalRect.Min.Y + static_cast<int32_t>(std::floor(Command.ScissorRect.Min.Y * ScaleY)),
                    PhysicalRect.Min.X + static_cast<int32_t>(std::ceil(Command.ScissorRect.Max.X * ScaleX)),
                    PhysicalRect.Min.Y + static_cast<int32_t>(std::ceil(Command.ScissorRect.Max.Y * ScaleY)));
                Scissor.Min.X = std::max(Scissor.Min.X, PhysicalRect.Min.X);
                Scissor.Min.Y = std::max(Scissor.Min.Y, PhysicalRect.Min.Y);
                Scissor.Max.X = std::min(Scissor.Max.X, PhysicalRect.Max.X);
                Scissor.Max.Y = std::min(Scissor.Max.Y, PhysicalRect.Max.Y);
                if (Scissor.Max.X < Scissor.Min.X) Scissor.Max.X = Scissor.Min.X;
                if (Scissor.Max.Y < Scissor.Min.Y) Scissor.Max.Y = Scissor.Min.Y;
            }

            if (!Pass->SetScissor(Scissor)
                || !Pass->BindVertexBuffer(GeometryIt->second->Vertices)
                || !Pass->BindIndexBuffer(GeometryIt->second->Indices)
                || !Pass->BindProgram(Program)
                || !Pass->BindTexture(0, *TextureBinding, Texture)
                || !Pass->BeginDrawUniforms())
            {
                return false;
            }

            if (!Pass->SetUniform(*ViewSizeBinding, ViewSize)
                || !Pass->SetUniform(*TranslationBinding, Command.Translation)
                || !Pass->SetUniform(*TransformBinding, Command.Transform)
                || !Pass->DrawIndexed(GeometryIt->second->IndexCount))
            {
                return false;
            }
        }

        return true;
    }

    bool ReleaseResources(const FSurfaceDrawList& ReleasedResources) override
    {
        if (!FThreadContext::CheckRenderThread("FSurfaceRenderer::ReleaseResources"))
            return false;
        if (!IsInitialized())
            return false;

        ReleaseCachedResources(ReleasedResources);
        return true;
    }

private:
    void ReleaseCachedResources(const FSurfaceDrawList& ReleasedResources)
    {
        for (uint64_t Handle : ReleasedResources.ReleasedGeometries)
            Geometries.erase(Handle);
        for (uint64_t Handle : ReleasedResources.ReleasedTextures)
            Textures.erase(Handle);
    }

    struct FCompiledGeometry
    {
        TSharedPtr<FVertexBuffer> Vertices;
        TSharedPtr<FIndexBuffer> Indices;
        uint32_t IndexCount = 0;
    };

    bool EnsureGeometry(const FSurfaceGeometry& Source)
    {
        if (Geometries.find(Source.Handle) != Geometries.end())
            return true;
        if (Source.Handle == 0 || Source.Vertices.IsEmpty() || Source.Indices.IsEmpty()
            || Source.Vertices.Num() > std::numeric_limits<uint32_t>::max() / sizeof(FSurfaceVertex)
            || Source.Indices.Num() > std::numeric_limits<uint32_t>::max() / sizeof(uint32_t))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] Rejected invalid geometry payload (handle={}, vertices={}, indices={}).",
                Source.Handle, Source.Vertices.Num(), Source.Indices.Num());
            return false;
        }

        std::unique_ptr<FCompiledGeometry> Geometry = std::make_unique<FCompiledGeometry>();
        Geometry->Vertices = MakeShared<FVertexBuffer>();
        Geometry->Indices = MakeShared<FIndexBuffer>();

        FRenderVertexBufferDesc VertexDesc;
        VertexDesc.Size = static_cast<uint32_t>(Source.Vertices.Num() * sizeof(FSurfaceVertex));
        VertexDesc.DebugName = "SurfaceDrawListVertices";
        VertexDesc.Layout.Stride = static_cast<uint16_t>(sizeof(FSurfaceVertex));
        VertexDesc.Layout.AttributeCount = 3;
        VertexDesc.Layout.Attributes[0] = {
            ERenderVertexElement::Position, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FSurfaceVertex, Position))
        };
        VertexDesc.Layout.Attributes[1] = {
            ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
            static_cast<uint16_t>(offsetof(FSurfaceVertex, Color))
        };
        VertexDesc.Layout.Attributes[2] = {
            ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
            static_cast<uint16_t>(offsetof(FSurfaceVertex, UV))
        };
        if (!Geometry->Vertices->Create(*Device, VertexDesc, Source.Vertices.GetData()))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] Failed to upload vertex data for geometry handle {}.",
                Source.Handle);
            return false;
        }

        FRenderIndexBufferDesc IndexDesc;
        IndexDesc.Size = static_cast<uint32_t>(Source.Indices.Num() * sizeof(uint32_t));
        IndexDesc.DebugName = "SurfaceDrawListIndices";
        IndexDesc.b32BitIndices = true;
        if (!Geometry->Indices->Create(*Device, IndexDesc, Source.Indices.GetData()))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] Failed to upload index data for geometry handle {}.",
                Source.Handle);
            return false;
        }

        Geometry->IndexCount = static_cast<uint32_t>(Source.Indices.Num());
        Geometries.emplace(Source.Handle, std::move(Geometry));
        return true;
    }

    bool EnsureTexture(const FSurfaceTextureResource& Source)
    {
        if (Textures.find(Source.Handle) != Textures.end())
            return true;
        if (Source.Handle == 0 || Source.Size.X <= 0 || Source.Size.Y <= 0
            || Source.Size.X > std::numeric_limits<uint16_t>::max()
            || Source.Size.Y > std::numeric_limits<uint16_t>::max())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] Rejected invalid texture payload (handle={}, size={}x{}).",
                Source.Handle, Source.Size.X, Source.Size.Y);
            return false;
        }

        const uint64_t ExpectedSize =
            static_cast<uint64_t>(Source.Size.X) * Source.Size.Y * 4u;
        if (ExpectedSize != static_cast<uint64_t>(Source.Pixels.Num())
            || ExpectedSize > SurfaceMaxTextureDataBytes
            || ExpectedSize > std::numeric_limits<uint32_t>::max())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] Texture handle {} has an invalid RGBA8 payload size.",
                Source.Handle);
            return false;
        }

        TSharedPtr<FTexture> Texture = MakeShared<FTexture>();
        FTextureDesc Desc;
        Desc.Width = static_cast<uint32_t>(Source.Size.X);
        Desc.Height = static_cast<uint32_t>(Source.Size.Y);
        Desc.Format = EPixelFormat::RGBA8;
        if (!Texture->Create(*Device, Desc)
            || !Texture->Update(
                0, 0, 0,
                static_cast<uint16_t>(Source.Size.X),
                static_cast<uint16_t>(Source.Size.Y),
                Source.Pixels.GetData(),
                static_cast<uint32_t>(ExpectedSize)))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] Failed to create or upload texture handle {} ({}x{}).",
                Source.Handle, Source.Size.X, Source.Size.Y);
            return false;
        }

        const ERHIFilter TextureFilter =
            Source.Sampling == ESurfaceTextureSampling::Nearest
                ? ERHIFilter::Nearest : ERHIFilter::Linear;
        FRHISamplerDesc Sampler;
        Sampler.MinFilter = TextureFilter;
        Sampler.MagFilter = TextureFilter;
        Sampler.MipFilter = ERHIFilter::Nearest;
        Sampler.AddressU = ERHIAddressMode::ClampToEdge;
        Sampler.AddressV = ERHIAddressMode::ClampToEdge;
        Sampler.AddressW = ERHIAddressMode::ClampToEdge;
        if (!Texture->SetSampler(*Device, Sampler))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceRenderer] Failed to configure the sampler for texture handle {}.",
                Source.Handle);
            return false;
        }

        Textures.emplace(Source.Handle, Texture);
        return true;
    }

    void Shutdown()
    {
        if (Device && Device->IsInitialized())
            Device->WaitIdle();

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
        bInitialized = false;
        ShaderPrograms = nullptr;
        Device = nullptr;
    }

    FRenderDevice* Device = nullptr;
    IShaderProgramFactory* ShaderPrograms = nullptr;
    TSharedPtr<FShaderProgram> Program;
    FShaderUniform* ViewSizeBinding = nullptr;
    FShaderUniform* TranslationBinding = nullptr;
    FShaderUniform* TransformBinding = nullptr;
    FShaderUniform* TextureBinding = nullptr;
    TSharedPtr<FTexture> WhiteTexture;
    std::unordered_map<uint64_t, std::unique_ptr<FCompiledGeometry>> Geometries;
    std::unordered_map<uint64_t, TSharedPtr<FTexture>> Textures;
    bool bInitialized = false;
};

SurfaceRenderer_API TUniquePtr<ISurfaceRenderer> CreateSurfaceRenderer(
    FRenderDevice& Device,
    IShaderProgramFactory& ShaderPrograms)
{
    FSurfaceRenderer* Renderer = new FSurfaceRenderer(Device, ShaderPrograms);
    if (!Renderer->Initialize())
    {
        delete Renderer;
        return nullptr;
    }
    return TUniquePtr<ISurfaceRenderer>(Renderer);
}
