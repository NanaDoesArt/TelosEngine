#include "Render/SurfaceCompositor.h"

#include "Core.h"
#include "RenderCore/RenderDevice.h"

void FSurfaceCompositor::AddLayer(ISurfaceRenderLayer* Layer)
{
    if (!Layer || ContainsLayer(Layer))
        return;

    int32_t InsertIndex = Layers.Num();
    for (int32_t Index = 0; Index < Layers.Num(); ++Index)
    {
        if (Layer->GetSortOrder() < Layers[Index]->GetSortOrder())
        {
            InsertIndex = Index;
            break;
        }
    }

    Layers.Emplace(nullptr);
    for (int32_t Index = Layers.Num() - 1; Index > InsertIndex; --Index)
        Layers[Index] = Layers[Index - 1];
    Layers[InsertIndex] = Layer;
}

bool FSurfaceCompositor::RemoveLayer(ISurfaceRenderLayer* Layer)
{
    for (int32_t Index = 0; Index < Layers.Num(); ++Index)
    {
        if (Layers[Index] == Layer)
        {
            Layers.RemoveAt(Index);
            return true;
        }
    }
    return false;
}

void FSurfaceCompositor::RemoveAllLayers()
{
    Layers.Empty();
}

bool FSurfaceCompositor::ContainsLayer(const ISurfaceRenderLayer* Layer) const
{
    for (const ISurfaceRenderLayer* Existing : Layers)
        if (Existing == Layer)
            return true;
    return false;
}

bool FSurfaceCompositor::HasOpaqueFullscreenBase(const FSurfaceRenderContext& Context) const
{
    return !Layers.IsEmpty() && Layers[0]
        && Layers[0]->CoversSurfaceOpaque(Context);
}

void FSurfaceCompositor::Render(FSurfaceRenderContext& Context)
{
    FRenderDevice* Device = Context.Target.GetRenderDevice();
    if (!Device || !Device->IsInitialized())
        return;

    RenderGraph.ReleaseAll();
    FRDGTextureRef Output = RenderGraph.RegisterExternalRenderTarget(Context.Target);
    if (!Output)
    {
        TELOS_LOG(LogCore, Warning,
            "[Surface] Failed to register the window output with RDG.");
        return;
    }

    int32_t LastLayerIndex = -1;
    for (int32_t Index = 0; Index < Layers.Num(); ++Index)
        if (Layers[Index])
            LastLayerIndex = Index;

    const bool bHasLayers = LastLayerIndex >= 0;
    const bool bSkipBackgroundClear = HasOpaqueFullscreenBase(Context);
    if (!bSkipBackgroundClear || !bHasLayers)
    {
        FRDGPassDesc ClearPass;
        ClearPass.Name = "SurfaceBackgroundClear";
        ClearPass.Type = ERDGPassType::Graphics;
        FRDGTextureAccess& ColorAccess = ClearPass.Textures.Emplace();
        ColorAccess.Texture = Output;
        ColorAccess.Access = ERDGResourceAccess::Write;
        ColorAccess.State = ERHIResourceState::ShaderResource;
        ClearPass.Execute.BindLambda(
            [&Context, Output, bPresent = !bHasLayers](FRDGPassContext& PassContext)
            {
                FRenderTargetResource* Target = PassContext.GetRenderTargetResource(Output);
                if (!Target || !Target->GetPrimaryPass())
                    return false;
                Target->GetPrimaryPass()->SetClearColor(Context.BackgroundColor);
                if (!PassContext.BeginRenderPass(Output, Target->GetRect(), true))
                    return false;
                return PassContext.EndRenderPass(bPresent);
            });
        if (!RenderGraph.AddPass(ClearPass))
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Failed to add the background clear pass to RDG.");
            RenderGraph.ReleaseAll();
            return;
        }
    }

    for (int32_t Index = 0; Index < Layers.Num(); ++Index)
    {
        ISurfaceRenderLayer* Layer = Layers[Index];
        if (!Layer)
            continue;

        const bool bFinalLayer = Index == LastLayerIndex;
        const bool bClearBeforeDraw = bSkipBackgroundClear && Index == 0;
        if (!Layer->AddToRenderGraph(
            RenderGraph, Context, Output, bFinalLayer, bClearBeforeDraw))
        {
            TELOS_LOG(LogCore, Warning,
                "[Surface] Layer '{}' failed to append its RDG composition pass.",
                Layer->GetLayerName());
            RenderGraph.ReleaseAll();
            return;
        }
    }

    const bool bExecuted = RenderGraph.Execute(*Device);
    RenderGraph.ReleaseAll();
    if (!bExecuted)
        TELOS_LOG(LogCore, Warning, "[Surface] Window composition RDG execution failed.");
}
