#pragma once

#include "SurfaceCoreAPI.h"
#include "Application/ApplicationEvent.h"
#include "Containers/String.h"
#include "Math/IntPoint.h"

class IUIDocument;
struct FUIRenderContext;

// Input/update calls normally run on the application thread. Render is invoked
// by Surface on its render thread. SurfaceCore serializes access to a context so
// document changes cannot race the corresponding render call.
class SurfaceCore_API IUIContext
{
public:
    virtual ~IUIContext() = default;

    virtual IUIDocument* LoadDocument(const FString& Path) = 0;
    virtual IUIDocument* LoadDocumentFromMemory(
        const FString& Rml,
        const FString& SourceName = FString("[memory document]")) = 0;

    virtual void Resize(const FIntPoint& Size, float DensityScale = 1.0f) = 0;

    // Returns true when the UI consumes the event. Events not consumed can
    // continue through Surface's normal input route to gameplay.
    virtual bool ProcessInputEvent(const FApplicationEvent& Event) = 0;

    virtual bool Update() = 0;
    virtual bool Render(const FUIRenderContext& RenderContext) = 0;
    virtual bool IsPointerOverUI() const = 0;
    virtual const FString& GetName() const = 0;
};

struct FUIContextDesc
{
    FString Name = "UIContext";
    FIntPoint Size = FIntPoint(1280, 720);
    float DensityScale = 1.0f;
};
