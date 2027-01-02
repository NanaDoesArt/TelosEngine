#pragma once

#include "SurfaceAPI.h"
#include "Delegates/Delegate.h"
#include "Viewport/SurfaceViewport.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "RenderCore/DrawItem.h"
#include "RenderCore/DrawList.h"

class Surface_API FSurfaceTextureViewport : public ISurfaceViewport
{
public:
    FSurfaceTextureViewport() = default;
    ~FSurfaceTextureViewport() override;

    FSurfaceTextureViewport(const FSurfaceTextureViewport&) = delete;
    FSurfaceTextureViewport& operator=(const FSurfaceTextureViewport&) = delete;

    bool Create(
        FRenderTargetResource& InTarget,
        FTexture& InTexture,
        FRenderDevice& Device,
        IShaderProgramFactory& ShaderPrograms,
        const FSurfaceViewportDefinition& InDefinition,
        ERenderUpscalingFilter UpscalingFilter = ERenderUpscalingFilter::Bilinear);
    void Destroy();

    const char* GetLayerName() const override { return Definition.DebugName.CStr(); }
    int32_t GetSortOrder() const override { return Definition.SortOrder; }
    void Render(FSurfaceRenderContext& Context) override;
    bool AddToRenderGraph(
        FRDGBuilder& Graph,
        FSurfaceRenderContext& Context,
        FRDGTextureRef Output,
        bool bFinalLayer,
        bool bClearBeforeDraw) override;
    bool CoversSurfaceOpaque(const FSurfaceRenderContext& Context) const override;

    const FSurfaceViewportDefinition& GetViewportDefinition() const override { return Definition; }
    FIntRect GetViewportRect() const override { return Definition.Rect; }
    bool IsViewportValid() const override;
    void OnSurfaceResized(const FSurfaceCoordinateSpace& CoordinateSpace) override;
    bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint& LocalPoint) override;

    DECLARE_EVENT_TwoParams(FSurfaceTextureViewport, FOnInput, const FApplicationEvent&, const FIntPoint&);
    FOnInput OnInput;
    void OnSurfaceFocusChanged(bool bFocused) override { OnFocusChanged.Broadcast(bFocused); }
    DECLARE_EVENT_OneParam(FSurfaceTextureViewport, FOnFocusChanged, bool);
    FOnFocusChanged OnFocusChanged;

    void SetRect(const FIntRect& InRect) { Definition.Rect = InRect; }
    FTexture* GetTexture() const { return Texture; }

private:
    void ClampRectToTarget();
    FIntRect GetPresentationRect() const;
    bool CreateQuad(uint32_t TextureWidth, uint32_t TextureHeight);

    FRenderTargetResource* Target = nullptr;
    FRenderDevice* Device = nullptr;
    FTexture* Texture = nullptr;
    FSurfaceViewportDefinition Definition;
    TUniquePtr<FRenderPass> Pass;
    TSharedPtr<FVertexBuffer> Quad;
    FDrawItem DrawItem;
    FDrawList DrawList;
    FDrawEmitState EmitState;
    FShaderUniform* TextureBinding = nullptr;
};
