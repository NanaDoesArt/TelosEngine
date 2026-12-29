#pragma once

#include "UI/UIRenderContext.h"
#include "UI/UIResourceProvider.h"

#include <RmlUi/Core/RenderInterface.h>

#include "RenderCore/GPUResources.h"
#include "RenderCore/Texture.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

class FRenderDevice;
class IShaderProgramFactory;

class FRmlUIRenderInterface final : public Rml::RenderInterface
{
public:
    bool Initialize(FRenderDevice& Device, IShaderProgramFactory& ShaderPrograms);
    void Shutdown();

    void SetResourceProvider(IUIResourceProvider* Provider);
    bool BeginRender(const FUIRenderContext& Context);
    void EndRender();

    Rml::CompiledGeometryHandle CompileGeometry(
        Rml::Span<const Rml::Vertex> Vertices,
        Rml::Span<const int> Indices) override;
    void RenderGeometry(
        Rml::CompiledGeometryHandle Geometry,
        Rml::Vector2f Translation,
        Rml::TextureHandle Texture) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle Geometry) override;

    Rml::TextureHandle LoadTexture(Rml::Vector2i& Dimensions, const Rml::String& Source) override;
    Rml::TextureHandle GenerateTexture(
        Rml::Span<const Rml::byte> Source,
        Rml::Vector2i SourceDimensions) override;
    void ReleaseTexture(Rml::TextureHandle Texture) override;

    void EnableScissorRegion(bool Enable) override;
    void SetScissorRegion(Rml::Rectanglei Region) override;
    void SetTransform(const Rml::Matrix4f* Transform) override;

private:
    struct FCompiledGeometry
    {
        TSharedPtr<FVertexBuffer> Vertices;
        TSharedPtr<FIndexBuffer> Indices;
        uint32_t IndexCount = 0;
    };

    Rml::TextureHandle CreateTexture(
        const uint8_t* Pixels,
        uint32_t Width,
        uint32_t Height,
        uint64_t DataSize);
    TSharedPtr<FTexture> FindTexture(Rml::TextureHandle Handle) const;
    void ApplyScissor(const FIntRect& Rect);

    FRenderDevice* Device = nullptr;
    FRenderPass* CurrentPass = nullptr;
    IUIResourceProvider* ResourceProvider = nullptr;

    TSharedPtr<FShaderProgram> Program;
    FShaderUniform* ViewSizeBinding = nullptr;
    FShaderUniform* TranslationBinding = nullptr;
    FShaderUniform* TransformBinding = nullptr;
    FShaderUniform* TextureBinding = nullptr;
    TSharedPtr<FTexture> WhiteTexture;

    std::unordered_map<Rml::CompiledGeometryHandle, std::unique_ptr<FCompiledGeometry>> Geometries;
    std::unordered_map<Rml::TextureHandle, TSharedPtr<FTexture>> Textures;
    Rml::Matrix4f CurrentTransform = Rml::Matrix4f::Identity();

    FIntPoint LogicalSize;
    FIntRect PhysicalRect;
    bool bScissorEnabled = false;
    uintptr_t NextGeometryHandle = 1;
    uintptr_t NextTextureHandle = 1;
};
