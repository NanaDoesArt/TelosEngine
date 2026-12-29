#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/String.h"

// A document belongs to a Surface context. Its handle becomes invalid when
// closed or when its owning context is destroyed.
class SurfaceCore_API ISurfaceDocument
{
public:
    virtual ~ISurfaceDocument() = default;

    virtual bool IsValid() const = 0;
    virtual bool IsVisible() const = 0;
    virtual FString GetTitle() const = 0;

    virtual void Show(bool bModal = false) = 0;
    virtual void Hide() = 0;
    virtual void Close() = 0;
};
