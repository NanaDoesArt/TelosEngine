#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"

#include <cstdint>
#include <functional>

class ISurfaceElement;

struct FSurfaceEvent
{
    FString Type;
    ISurfaceElement* TargetElement = nullptr;
    ISurfaceElement* CurrentElement = nullptr;

    // Set these from the callback to interrupt subsequent event propagation.
    bool bStopPropagation = false;
    bool bStopImmediatePropagation = false;
};

using FSurfaceEventCallback = std::function<void(FSurfaceEvent&)>;
using FSurfaceEventSubscriptionId = uint64_t;
constexpr FSurfaceEventSubscriptionId InvalidSurfaceEventSubscriptionId = 0;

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

    // Returns the concatenated text descendants, excluding markup.
    virtual FString GetTextContent() const = 0;
    // Replaces all children with one text node (or clears them for empty text).
    virtual void SetTextContent(const FString& Text) = 0;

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

    virtual FSurfaceEventSubscriptionId AddEventListener(
        const FString& EventType,
        FSurfaceEventCallback Callback,
        bool bCapture = false) = 0;
    virtual bool RemoveEventListener(FSurfaceEventSubscriptionId SubscriptionId) = 0;

    virtual ISurfaceElement* GetElementById(const FString& Id) = 0;
    virtual ISurfaceElement* QuerySelector(const FString& Selector) = 0;
    virtual void QuerySelectorAll(
        const FString& Selector,
        TArray<ISurfaceElement*>& OutElements) = 0;

    // Children are reparented within the same document; their handles remain valid.
    virtual bool AppendChild(ISurfaceElement& Child) = 0;
    virtual bool InsertChild(ISurfaceElement& Child, int32_t Index) = 0;
    // Removes and destroys a direct child; its non-owning handle becomes invalid.
    virtual bool RemoveChild(ISurfaceElement& Child) = 0;

    virtual ISurfaceElement* GetParentElement() = 0;
    virtual int32_t GetChildCount() const = 0;
    virtual ISurfaceElement* GetChild(int32_t Index) = 0;
};
