#include "RenderCore/Renderer.h"

void FRenderer::AddLayer(IRenderLayer* Layer)
{
    if (!Layer || ContainsLayer(Layer))
    {
        return;
    }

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
    {
        Layers[Index] = Layers[Index - 1];
    }
    Layers[InsertIndex] = Layer;
}

bool FRenderer::RemoveLayer(IRenderLayer* Layer)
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

void FRenderer::RemoveAllLayers()
{
    Layers.Empty();
}

bool FRenderer::ContainsLayer(const IRenderLayer* Layer) const
{
    for (const IRenderLayer* Existing : Layers)
    {
        if (Existing == Layer)
        {
            return true;
        }
    }

    return false;
}

void FRenderer::Render(FRenderContext& Context)
{
    for (IRenderLayer* Layer : Layers)
    {
        if (Layer)
        {
            Layer->Render(Context);
        }
    }
}
