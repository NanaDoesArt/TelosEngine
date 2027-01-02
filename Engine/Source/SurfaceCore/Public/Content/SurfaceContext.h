#pragma once

#include "SurfaceCoreAPI.h"
#include "Input/SurfaceInputEvent.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Content/SurfaceCoordinateSpace.h"
#include "Containers/String.h"
#include "Rendering/SurfaceDrawList.h"

class ISurfaceDocument;

class SurfaceCore_API ISurfaceContext
{
public:
    virtual ~ISurfaceContext() = default;

    // Loads a document written in the backend-neutral Surface XML profile (.xml).
    virtual ISurfaceDocument* LoadDocument(const FString& Path) = 0;
    virtual ISurfaceDocument* LoadDocumentFromMemory(
        const FString& Xml,
        const FString& SourceName = FString("[memory document]")) = 0;

    virtual void Resize(const FSurfaceCoordinateSpace& CoordinateSpace) = 0;
    virtual FSurfaceCoordinateSpace GetCoordinateSpace() const = 0;
    virtual bool ProcessInputEvent(const FSurfaceInputEvent& Event) = 0;
    virtual bool Update() = 0;

    // Builds CPU-side render data. Implementations must not issue GPU commands.
    virtual bool BuildDrawList(FSurfaceDrawList& OutDrawList) = 0;

    virtual bool IsPointerOverContent() const = 0;
    // Tests a non-mouse pointer position in this context's logical coordinates.
    // Backends that do not expose element hit-testing may retain the legacy query.
    virtual bool IsPointerOverContentAt(const FVector2f& LogicalPosition) const
    {
        (void)LogicalPosition;
        return IsPointerOverContent();
    }

    // True while a UI control owns keyboard focus. Surface uses this to keep
    // keyboard/text events from leaking into the underlying scene target.
    virtual bool HasKeyboardFocus() const { return false; }
    virtual void ClearKeyboardFocus() {}
    // True while a modal document is visible; Surface routes all input exclusively to this context.
    virtual bool IsModal() const { return false; }
    virtual const FString& GetName() const = 0;
};

struct FSurfaceContextDesc
{
    FString Name = "SurfaceContext";
    FSurfaceCoordinateSpace CoordinateSpace;
};
