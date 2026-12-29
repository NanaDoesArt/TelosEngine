#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/String.h"

// A document is owned by its IUIContext. Its handle becomes invalid when the
// document is closed or the context is destroyed.
class SurfaceCore_API IUIDocument
{
public:
    virtual ~IUIDocument() = default;

    virtual bool IsValid() const = 0;
    virtual bool IsVisible() const = 0;
    virtual FString GetTitle() const = 0;

    virtual void Show(bool bModal = false) = 0;
    virtual void Hide() = 0;
    virtual void Close() = 0;
};
