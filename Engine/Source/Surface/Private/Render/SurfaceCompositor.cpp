#include "Render/SurfaceCompositor.h"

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
    for (int32_t Index = 0; Index < Layers.Num(); ++Index)
    {
        ISurfaceRenderLayer* Layer = Layers[Index];
        if (!Layer)
            continue;

        FSurfaceRenderContext LayerContext = Context;
        LayerContext.bClearBeforeLayer =
            Context.bClearBeforeLayer && Index == 0;
        LayerContext.bIsFinalLayer = Index == Layers.Num() - 1;
        Layer->Render(LayerContext);
    }
}
