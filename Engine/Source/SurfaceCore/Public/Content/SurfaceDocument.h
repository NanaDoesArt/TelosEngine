#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/String.h"
#include "Containers/Array.h"

class ISurfaceElement;

// A document belongs to a Surface context. Its handle becomes invalid when
// closed or when its owning context is destroyed.
class SurfaceCore_API ISurfaceDocument
{
public:
    virtual ~ISurfaceDocument() = default;

    virtual bool IsValid() const = 0;
    virtual bool IsVisible() const = 0;
    virtual FString GetTitle() const = 0;

    virtual ISurfaceElement* GetRootElement() = 0;
    // Creates detached nodes owned by this document until attached or closed.
    virtual ISurfaceElement* CreateElement(const FString& TagName) = 0;
    virtual ISurfaceElement* CreateTextNode(const FString& Text) = 0;
    virtual ISurfaceElement* GetElementById(const FString& Id) = 0;
    virtual ISurfaceElement* QuerySelector(const FString& Selector) = 0;
    virtual void QuerySelectorAll(
        const FString& Selector,
        TArray<ISurfaceElement*>& OutElements) = 0;

    virtual void Show(bool bModal = false) = 0;
    virtual void Hide() = 0;
    virtual void Close() = 0;
};
