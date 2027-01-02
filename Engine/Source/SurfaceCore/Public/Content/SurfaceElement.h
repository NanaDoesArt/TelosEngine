#pragma once

#include "SurfaceCoreAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Math/Vector2D.h"
#include "Input/SurfaceInputEvent.h"

#include <cstdint>
#include <functional>
#include <memory>

class ISurfaceElement;
class FSurfaceElementImpl;
struct FSurfaceElementHandleState;

// A weak reference to a document element. It never keeps the document alive
// and becomes invalid when the element is removed, its document closes, or its
// owning content context is destroyed.
class SurfaceCore_API FSurfaceElementHandle
{
public:
    FSurfaceElementHandle() = default;

    bool IsValid() const;
    ISurfaceElement* Get() const;
    explicit operator bool() const { return IsValid(); }

private:
    explicit FSurfaceElementHandle(
        const std::shared_ptr<FSurfaceElementHandleState>& InState);

    std::weak_ptr<FSurfaceElementHandleState> State;

    friend class FSurfaceElementImpl;
};

// Resolved element geometry in the owning context's logical coordinate space.
// BorderSize excludes margins; ClientSize excludes borders and scrollbars.
struct FSurfaceElementLayout
{
    FVector2f AbsolutePosition;
    FVector2f BorderSize;
    FVector2f ClientSize;
    FVector2f ScrollPosition;
    FVector2f ScrollExtent;
    bool bHasLayout = false;
    bool bVisible = false;
};

struct FSurfacePointerEventData
{
    ESurfacePointerType Type = ESurfacePointerType::Mouse;
    uint64_t DeviceId = 0;
    uint64_t PointerId = 0;
    int32_t Button = -1;
    uint64_t Buttons = 0;
    FVector2f Position;
    FVector2f Delta;
    float Pressure = 0.0f;
    float TiltX = 0.0f;
    float TiltY = 0.0f;
    float Rotation = 0.0f;
    bool bPrimary = false;
    bool bInContact = false;
    bool bEraser = false;
};

struct FSurfaceKeyboardEventData
{
    ESurfaceKey Key = ESurfaceKey::Unknown;
    ESurfaceKey PhysicalKey = ESurfaceKey::Unknown;
    ESurfaceInputModifier Modifiers = ESurfaceInputModifier::None;
    FString Text;
    int32_t TextStart = 0;
    int32_t TextLength = 0;
    bool bRepeat = false;
};

struct FSurfaceEvent
{
    FString Type;
    ISurfaceElement* TargetElement = nullptr;
    ISurfaceElement* CurrentElement = nullptr;
    bool bHasPointerData = false;
    FSurfacePointerEventData Pointer;
    bool bHasKeyboardData = false;
    FSurfaceKeyboardEventData Keyboard;
    bool bFocusVisible = false;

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
    virtual FSurfaceElementHandle GetHandle() const = 0;
    virtual FString GetId() const = 0;
    virtual FString GetTagName() const = 0;

    // Returns current resolved geometry. Call after the owning context Update().
    virtual FSurfaceElementLayout GetLayout() const = 0;
    virtual bool IsPointInside(const FVector2f& ContextPoint) const = 0;

    // Direct style overrides, independent of the serialized style attribute.
    virtual bool SetStyleProperty(const FString& Name, const FString& Value) = 0;
    virtual void RemoveStyleProperty(const FString& Name) = 0;
    virtual void SetScrollPosition(const FVector2f& Position) = 0;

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
