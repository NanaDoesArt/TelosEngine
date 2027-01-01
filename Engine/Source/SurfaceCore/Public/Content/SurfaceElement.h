#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"

#include <cstdint>

class ISurfaceElement;

// Non-owning handle to an element in a Surface document. Handles remain allocated
// until their owning document/context is destroyed; IsValid() becomes false when
// the underlying element is removed or its document is closed.
class SurfaceCore_API ISurfaceElement
{
public:
    virtual ~ISurfaceElement() = default;

    virtual bool IsValid() const = 0;
    virtual FString GetId() const = 0;
    virtual FString GetTagName() const = 0;

    virtual bool HasAttribute(const FString& Name) const = 0;
    virtual FString GetAttribute(const FString& Name) const = 0;
    virtual void SetAttribute(const FString& Name, const FString& Value) = 0;
    virtual void RemoveAttribute(const FString& Name) = 0;

    virtual FString GetClassNames() const = 0;
    virtual void SetClassNames(const FString& Names) = 0;
    virtual void SetClass(const FString& Name, bool bEnabled) = 0;
    virtual bool IsClassSet(const FString& Name) const = 0;
    virtual void SetPseudoClass(const FString& Name, bool bEnabled) = 0;

    virtual bool Focus(bool bFocusVisible = false) = 0;
    virtual void Blur() = 0;

    virtual ISurfaceElement* GetElementById(const FString& Id) = 0;
    virtual ISurfaceElement* QuerySelector(const FString& Selector) = 0;
    virtual void QuerySelectorAll(
        const FString& Selector,
        TArray<ISurfaceElement*>& OutElements) = 0;

    virtual ISurfaceElement* GetParentElement() = 0;
    virtual int32_t GetChildCount() const = 0;
    virtual ISurfaceElement* GetChild(int32_t Index) = 0;
};
