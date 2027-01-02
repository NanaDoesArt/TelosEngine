#include "SurfaceRuntimeBackend.h"

#include "Core.h"
#include "Rendering/SurfaceDrawList.h"
#include "RmlUI/RmlUISystemInterfaces.h"
#include "RmlUI/RmlUIRenderInterface.h"
#include "Content/SurfaceDocument.h"
#include "Content/SurfaceElement.h"
#include "Content/SurfaceElementHandlePrivate.h"
#include "Markup/SurfaceMarkupFrontend.h"
#include "Misc/FileSystem.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/ObserverPtr.h>
#include <RmlUi/Core/TextInputHandler.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/EventListener.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <vector>
#include <utility>

class FRmlUISurfaceRuntimeBackend;
class FSurfaceContextImpl;

namespace
{
    Rml::Input::KeyIdentifier ToRmlKey(ESurfaceKey Key)
    {
        const uint16_t Value = static_cast<uint16_t>(Key);
        const uint16_t FirstLetter = static_cast<uint16_t>(ESurfaceKey::A);
        const uint16_t FirstDigit = static_cast<uint16_t>(ESurfaceKey::Num0);
        const uint16_t FirstFunction = static_cast<uint16_t>(ESurfaceKey::F1);
        const uint16_t FirstNumpad = static_cast<uint16_t>(ESurfaceKey::Numpad0);

        if (Value >= FirstLetter && Value <= static_cast<uint16_t>(ESurfaceKey::Z))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_A) + Value - FirstLetter);
        if (Value >= FirstDigit && Value <= static_cast<uint16_t>(ESurfaceKey::Num9))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_0) + Value - FirstDigit);
        if (Value >= FirstFunction && Value <= static_cast<uint16_t>(ESurfaceKey::F12))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_F1) + Value - FirstFunction);
        if (Value >= FirstNumpad && Value <= static_cast<uint16_t>(ESurfaceKey::Numpad9))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_NUMPAD0) + Value - FirstNumpad);

        switch (Key)
        {
        case ESurfaceKey::Space: return Rml::Input::KI_SPACE;
        case ESurfaceKey::Minus: return Rml::Input::KI_OEM_MINUS;
        case ESurfaceKey::Equals: return Rml::Input::KI_OEM_PLUS;
        case ESurfaceKey::LeftBracket: return Rml::Input::KI_OEM_4;
        case ESurfaceKey::RightBracket: return Rml::Input::KI_OEM_6;
        case ESurfaceKey::Backslash: return Rml::Input::KI_OEM_5;
        case ESurfaceKey::Semicolon: return Rml::Input::KI_OEM_1;
        case ESurfaceKey::Apostrophe: return Rml::Input::KI_OEM_7;
        case ESurfaceKey::Grave: return Rml::Input::KI_OEM_3;
        case ESurfaceKey::Comma: return Rml::Input::KI_OEM_COMMA;
        case ESurfaceKey::Period: return Rml::Input::KI_OEM_PERIOD;
        case ESurfaceKey::Slash: return Rml::Input::KI_OEM_2;
        case ESurfaceKey::Backspace: return Rml::Input::KI_BACK;
        case ESurfaceKey::Tab: return Rml::Input::KI_TAB;
        case ESurfaceKey::Enter: return Rml::Input::KI_RETURN;
        case ESurfaceKey::Escape: return Rml::Input::KI_ESCAPE;
        case ESurfaceKey::PageUp: return Rml::Input::KI_PRIOR;
        case ESurfaceKey::PageDown: return Rml::Input::KI_NEXT;
        case ESurfaceKey::End: return Rml::Input::KI_END;
        case ESurfaceKey::Home: return Rml::Input::KI_HOME;
        case ESurfaceKey::Left: return Rml::Input::KI_LEFT;
        case ESurfaceKey::Up: return Rml::Input::KI_UP;
        case ESurfaceKey::Right: return Rml::Input::KI_RIGHT;
        case ESurfaceKey::Down: return Rml::Input::KI_DOWN;
        case ESurfaceKey::Insert: return Rml::Input::KI_INSERT;
        case ESurfaceKey::Delete: return Rml::Input::KI_DELETE;
        case ESurfaceKey::Pause: return Rml::Input::KI_PAUSE;
        case ESurfaceKey::CapsLock: return Rml::Input::KI_CAPITAL;
        case ESurfaceKey::NumLock: return Rml::Input::KI_NUMLOCK;
        case ESurfaceKey::ScrollLock: return Rml::Input::KI_SCROLL;
        case ESurfaceKey::PrintScreen: return Rml::Input::KI_SNAPSHOT;
        case ESurfaceKey::Menu: return Rml::Input::KI_APPS;
        case ESurfaceKey::LeftShift: return Rml::Input::KI_LSHIFT;
        case ESurfaceKey::RightShift: return Rml::Input::KI_RSHIFT;
        case ESurfaceKey::LeftControl: return Rml::Input::KI_LCONTROL;
        case ESurfaceKey::RightControl: return Rml::Input::KI_RCONTROL;
        case ESurfaceKey::LeftAlt: return Rml::Input::KI_LMENU;
        case ESurfaceKey::RightAlt: return Rml::Input::KI_RMENU;
        case ESurfaceKey::LeftSuper: return Rml::Input::KI_LWIN;
        case ESurfaceKey::RightSuper: return Rml::Input::KI_RWIN;
        case ESurfaceKey::NumpadDivide: return Rml::Input::KI_DIVIDE;
        case ESurfaceKey::NumpadMultiply: return Rml::Input::KI_MULTIPLY;
        case ESurfaceKey::NumpadMinus: return Rml::Input::KI_SUBTRACT;
        case ESurfaceKey::NumpadPlus: return Rml::Input::KI_ADD;
        case ESurfaceKey::NumpadEnter: return Rml::Input::KI_NUMPADENTER;
        case ESurfaceKey::NumpadPeriod: return Rml::Input::KI_DECIMAL;
        default: return Rml::Input::KI_UNKNOWN;
        }
    }

    int ToRmlModifiers(ESurfaceInputModifier Modifiers)
    {
        int Result = 0;
        if (HasSurfaceModifier(Modifiers, ESurfaceInputModifier::Control))
            Result |= Rml::Input::KM_CTRL;
        if (HasSurfaceModifier(Modifiers, ESurfaceInputModifier::Shift))
            Result |= Rml::Input::KM_SHIFT;
        if (HasSurfaceModifier(Modifiers, ESurfaceInputModifier::Alt))
            Result |= Rml::Input::KM_ALT;
        if (HasSurfaceModifier(Modifiers, ESurfaceInputModifier::Super))
            Result |= Rml::Input::KM_META;
        if (HasSurfaceModifier(Modifiers, ESurfaceInputModifier::CapsLock))
            Result |= Rml::Input::KM_CAPSLOCK;
        if (HasSurfaceModifier(Modifiers, ESurfaceInputModifier::NumLock))
            Result |= Rml::Input::KM_NUMLOCK;
        return Result;
    }

    int ToRmlMouseButton(ESurfaceMouseButton Button)
    {
        switch (Button)
        {
        case ESurfaceMouseButton::Left: return 0;
        case ESurfaceMouseButton::Right: return 1;
        case ESurfaceMouseButton::Middle: return 2;
        default: return -1;
        }
    }
}

class FSurfaceDocumentImpl;

class FSurfaceEventListenerImpl final
    : public Rml::EventListener
    , public std::enable_shared_from_this<FSurfaceEventListenerImpl>
{
public:
    FSurfaceEventListenerImpl(
        FSurfaceDocumentImpl& InOwnerDocument,
        Rml::Element& InTarget,
        FSurfaceEventSubscriptionId InSubscriptionId,
        const FString& InEventType,
        FSurfaceEventCallback InCallback,
        bool bInCapture);

    void ProcessEvent(Rml::Event& Event) override;
    void OnAttach(Rml::Element* Element) override;
    void OnDetach(Rml::Element* Element) override;

    void Deactivate()
    {
        bActive = false;
        Callback = {};
    }

    Rml::Element* GetTargetElement() const { return Target.get(); }
    const Rml::String& GetEventType() const { return EventType; }
    FSurfaceEventSubscriptionId GetSubscriptionId() const { return SubscriptionId; }
    bool IsCapture() const { return bCapture; }
    bool IsAttached() const { return bAttached; }

private:
    FSurfaceDocumentImpl& OwnerDocument;
    Rml::ObserverPtr<Rml::Element> Target;
    FSurfaceEventSubscriptionId SubscriptionId = InvalidSurfaceEventSubscriptionId;
    Rml::String EventType;
    FSurfaceEventCallback Callback;
    bool bCapture = false;
    bool bActive = true;
    bool bAttached = false;
};

class FSurfaceElementImpl : public ISurfaceElement
{
public:
    FSurfaceElementImpl(
        FRmlUISurfaceRuntimeBackend& InManager,
        FSurfaceDocumentImpl& InOwnerDocument,
        Rml::Element& InElement);

    ~FSurfaceElementImpl() override;

    bool IsValid() const override;
    FSurfaceElementHandle GetHandle() const override;
    FString GetId() const override;
    FString GetTagName() const override;
    FSurfaceElementLayout GetLayout() const override;
    bool IsPointInside(const FVector2f& ContextPoint) const override;
    bool SetStyleProperty(const FString& Name, const FString& Value) override;
    void RemoveStyleProperty(const FString& Name) override;
    void SetScrollPosition(const FVector2f& Position) override;
    FString GetTextContent() const override;
    void SetTextContent(const FString& Text) override;
    bool HasAttribute(const FString& Name) const override;
    FString GetAttribute(const FString& Name) const override;
    void SetAttribute(const FString& Name, const FString& Value) override;
    void RemoveAttribute(const FString& Name) override;
    FString GetClassNames() const override;
    void SetClassNames(const FString& Names) override;
    void SetClass(const FString& Name, bool bEnabled) override;
    bool IsClassSet(const FString& Name) const override;
    void SetPseudoClass(const FString& Name, bool bEnabled) override;
    bool Focus(bool bFocusVisible) override;
    void Blur() override;
    FSurfaceEventSubscriptionId AddEventListener(
        const FString& EventType,
        FSurfaceEventCallback Callback,
        bool bCapture) override;
    bool RemoveEventListener(FSurfaceEventSubscriptionId SubscriptionId) override;
    ISurfaceElement* GetElementById(const FString& Id) override;
    ISurfaceElement* QuerySelector(const FString& Selector) override;
    void QuerySelectorAll(
        const FString& Selector,
        TArray<ISurfaceElement*>& OutElements) override;
    bool AppendChild(ISurfaceElement& Child) override;
    bool InsertChild(ISurfaceElement& Child, int32 Index) override;
    bool RemoveChild(ISurfaceElement& Child) override;
    ISurfaceElement* GetParentElement() override;
    int32 GetChildCount() const override;
    ISurfaceElement* GetChild(int32 Index) override;

    Rml::Element* GetNativeElement() const { return Element.get(); }

private:
    FRmlUISurfaceRuntimeBackend& Manager;
    FSurfaceDocumentImpl& OwnerDocument;
    Rml::ObserverPtr<Rml::Element> Element;
    std::shared_ptr<FSurfaceElementHandleState> HandleState;
};

class FSurfaceDocumentImpl : public ISurfaceDocument
{
public:
    FSurfaceDocumentImpl(
        FRmlUISurfaceRuntimeBackend& InManager,
        Rml::ElementDocument* InDocument)
        : Manager(InManager), Document(InDocument)
    {
    }

    bool IsValid() const override;
    bool IsVisible() const override;
    FString GetTitle() const override;
    ISurfaceElement* GetRootElement() override;
    ISurfaceElement* CreateElement(const FString& TagName) override;
    ISurfaceElement* CreateTextNode(const FString& Text) override;
    ISurfaceElement* GetElementById(const FString& Id) override;
    ISurfaceElement* QuerySelector(const FString& Selector) override;
    void QuerySelectorAll(
        const FString& Selector,
        TArray<ISurfaceElement*>& OutElements) override;
    void Show(bool bModal) override;
    void Hide() override;
    void Close() override;

    void Invalidate()
    {
        DetachEventListeners();
        DetachedElements.clear();
        Document = nullptr;
    }

    bool IsDocumentRoot(const Rml::Element* Element) const
    {
        return Document == Element;
    }

    Rml::ElementPtr CreateNativeTextNode(const FString& Text)
    {
        return Document ? Document->CreateTextNode(Text.CStr()) : Rml::ElementPtr();
    }

    Rml::ElementPtr DetachElement(Rml::Element* Element)
    {
        if (!Element || IsDocumentRoot(Element))
            return {};

        if (Rml::Element* Parent = Element->GetParentNode())
            return Parent->RemoveChild(Element);

        for (auto It = DetachedElements.begin(); It != DetachedElements.end(); ++It)
        {
            if (It->get() != Element)
                continue;

            Rml::ElementPtr OwnedElement = std::move(*It);
            DetachedElements.erase(It);
            return OwnedElement;
        }
        return {};
    }

    bool IsModal() const
    {
        return Document && Document->IsModal();
    }

    FSurfaceEventSubscriptionId AddEventListener(
        Rml::Element& Element,
        const FString& EventType,
        FSurfaceEventCallback Callback,
        bool bCapture)
    {
        if (!Document || EventType.IsEmpty() || !Callback)
            return InvalidSurfaceEventSubscriptionId;

        FSurfaceEventSubscriptionId SubscriptionId = NextEventSubscriptionId++;
        if (SubscriptionId == InvalidSurfaceEventSubscriptionId)
            SubscriptionId = NextEventSubscriptionId++;

        auto Listener = std::make_shared<FSurfaceEventListenerImpl>(
            *this, Element, SubscriptionId, EventType, eastl::move(Callback), bCapture);
        Element.AddEventListener(EventType.CStr(), Listener.get(), bCapture);
        EventListeners.emplace_back(eastl::move(Listener));
        return SubscriptionId;
    }

    bool RemoveEventListener(FSurfaceEventSubscriptionId SubscriptionId)
    {
        for (auto It = EventListeners.begin(); It != EventListeners.end(); ++It)
        {
            const std::shared_ptr<FSurfaceEventListenerImpl>& Listener = *It;
            if (!Listener || Listener->GetSubscriptionId() != SubscriptionId)
                continue;

            if (Rml::Element* Target = Listener->GetTargetElement())
            {
                if (Listener->IsAttached())
                {
                    Target->RemoveEventListener(
                        Listener->GetEventType(), Listener.get(), Listener->IsCapture());
                }
            }
            Listener->Deactivate();
            EventListeners.erase(It);
            return true;
        }
        return false;
    }

    void DetachEventListeners()
    {
        for (const std::shared_ptr<FSurfaceEventListenerImpl>& Listener : EventListeners)
        {
            if (!Listener)
                continue;

            if (Rml::Element* Target = Listener->GetTargetElement())
            {
                if (Listener->IsAttached())
                {
                    Target->RemoveEventListener(
                        Listener->GetEventType(), Listener.get(), Listener->IsCapture());
                }
            }
            Listener->Deactivate();
        }
        EventListeners.clear();
    }

    void PruneDetachedEventListeners()
    {
        EventListeners.erase(
            std::remove_if(
                EventListeners.begin(),
                EventListeners.end(),
                [](const std::shared_ptr<FSurfaceEventListenerImpl>& Listener)
                {
                    return !Listener || !Listener->IsAttached();
                }),
            EventListeners.end());
    }

    ISurfaceElement* WrapElement(Rml::Element* Element)
    {
        if (!Element)
            return nullptr;

        for (const std::unique_ptr<FSurfaceElementImpl>& Handle : ElementHandles)
            if (Handle && Handle->GetNativeElement() == Element)
                return Handle.get();

        ElementHandles.emplace_back(
            std::make_unique<FSurfaceElementImpl>(Manager, *this, *Element));
        return ElementHandles.back().get();
    }

private:
    FRmlUISurfaceRuntimeBackend& Manager;
    Rml::ElementDocument* Document = nullptr;
    std::vector<std::unique_ptr<FSurfaceElementImpl>> ElementHandles;
    std::vector<Rml::ElementPtr> DetachedElements;
    std::vector<std::shared_ptr<FSurfaceEventListenerImpl>> EventListeners;
    FSurfaceEventSubscriptionId NextEventSubscriptionId = 1;
};

class FRmlUISurfaceRuntimeBackend : public ISurfaceRuntimeBackend
{
public:
    ~FRmlUISurfaceRuntimeBackend() override;

    bool Initialize() override
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        if (bInitialized)
            return true;
        if (GActiveManager && GActiveManager != this)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] RmlUi is process-global; another SurfaceCore runtime already owns it.");
            return false;
        }

        Renderer.SetResourceProvider(ResourceProvider);
        FileInterface.SetResourceProvider(ResourceProvider);
        SystemInterface.SetPlatformServices(PlatformServices);
        Rml::SetTextInputHandler(
            static_cast<Rml::TextInputHandler*>(TextInputHandler.GetHandler()));
        Rml::SetSystemInterface(static_cast<Rml::SystemInterface*>(SystemInterface.GetInterface()));
        Rml::SetFileInterface(static_cast<Rml::FileInterface*>(FileInterface.GetInterface()));
        Rml::SetRenderInterface(static_cast<Rml::RenderInterface*>(Renderer.GetInterface()));
        if (!Rml::Initialise())
        {
            Rml::SetRenderInterface(nullptr);
            Rml::SetFileInterface(nullptr);
            Rml::SetSystemInterface(nullptr);
            Rml::SetTextInputHandler(nullptr);
            ResourceProvider = nullptr;
            Renderer.SetResourceProvider(nullptr);
            FileInterface.SetResourceProvider(nullptr);
            PlatformServices = nullptr;
            SystemInterface.SetPlatformServices(nullptr);
            TELOS_LOG(LogCore, Error, "[SurfaceCore] RmlUi initialization failed.");
            return false;
        }

        GActiveManager = this;
        bInitialized = true;
        return true;
    }

    void Shutdown() override;

    bool IsInitialized() const override
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        return bInitialized;
    }

    ISurfaceContext* CreateContext(const FSurfaceContextDesc& Desc) override;
    bool DestroyContext(ISurfaceContext& Context) override;

    void SetResourceProvider(ISurfaceResourceProvider* Provider) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        if (ResourceProvider == Provider)
            return;
        if (!Contexts.empty())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] The resource provider cannot be replaced while content contexts are alive. Install it before creating windows or contexts.");
            return;
        }
        ResourceProvider = Provider;
        Renderer.SetResourceProvider(Provider);
        FileInterface.SetResourceProvider(Provider);
    }

    void SetPlatformServices(ISurfacePlatformServices* Services) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        PlatformServices = Services;
        SystemInterface.SetPlatformServices(Services);
    }

    bool LoadFontFace(const FString& Path, bool bFallback) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        if (!bInitialized || Path.IsEmpty())
            return false;
        if (!Rml::LoadFontFace(Path.CStr(), bFallback))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Failed to load font face '{}'. Check the installed resource provider and font path.",
                Path.CStr());
            return false;
        }
        return true;
    }

    bool BuildDrawList(Rml::Context& Context, FSurfaceDrawList& DrawList)
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        if (!bInitialized || !Renderer.BeginDrawList(DrawList))
            return false;
        const bool bBuilt = Context.Render();
        Renderer.EndDrawList();
        return bBuilt;
    }

    bool CollectReleasedResources(FSurfaceDrawList& OutReleasedResources) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        OutReleasedResources.Reset();
        if (!bInitialized)
            return false;

        Renderer.CollectReleasedResources(OutReleasedResources);
        return !OutReleasedResources.ReleasedGeometries.IsEmpty()
            || !OutReleasedResources.ReleasedTextures.IsEmpty();
    }

    bool LoadFile(const FString& Path, TArray<uint8_t>& OutData)
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        OutData.Empty();
        if (Path.IsEmpty())
            return false;

        // A host resource provider is authoritative. Filesystem fallback is only
        // available to standalone development runtimes without an installed provider.
        constexpr uint64_t MaxSurfaceResourceBytes = 64ull * 1024ull * 1024ull;
        if (ResourceProvider)
        {
            if (!ResourceProvider->LoadFile(Path, OutData))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SurfaceCore] Resource provider could not read '{}'.",
                    Path.CStr());
                return false;
            }
        }
        else if (!FFileSystem::ReadFile(Path, OutData, MaxSurfaceResourceBytes))
        {
            TELOS_LOG(LogCore, Warning,
                "[SurfaceCore] Development filesystem could not read '{}'.",
                Path.CStr());
            return false;
        }

        if (static_cast<uint64_t>(OutData.Num()) > MaxSurfaceResourceBytes)
        {
            OutData.Empty();
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Resource '{}' exceeds the 64 MiB Surface resource limit.",
                Path.CStr());
            return false;
        }
        return true;
    }

    mutable std::recursive_mutex Mutex;
    FRmlUISystemInterface SystemInterface;
    FRmlUITextInputHandler TextInputHandler;
    FRmlUIFileInterface FileInterface;
    FRmlUIRenderInterface Renderer;

private:
    friend class FSurfaceContextImpl;
    friend class FSurfaceDocumentImpl;

    bool DestroyContextUnlocked(FSurfaceContextImpl& Context);

    ISurfaceResourceProvider* ResourceProvider = nullptr;
    ISurfacePlatformServices* PlatformServices = nullptr;
    std::vector<std::unique_ptr<FSurfaceContextImpl>> Contexts;
    bool bInitialized = false;
    static FRmlUISurfaceRuntimeBackend* GActiveManager;
};

FRmlUISurfaceRuntimeBackend* FRmlUISurfaceRuntimeBackend::GActiveManager = nullptr;

class FSurfaceContextImpl : public ISurfaceContext
{
public:
    FSurfaceContextImpl(
        FRmlUISurfaceRuntimeBackend& InManager,
        Rml::Context& InContext,
        const FString& InName,
        const FSurfaceCoordinateSpace& InCoordinateSpace)
        : Manager(InManager), Context(&InContext), Name(InName),
          CoordinateSpace(InCoordinateSpace)
    {
    }

    ~FSurfaceContextImpl() override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        InvalidateDocuments();
        if (Context && Manager.bInitialized)
            Rml::RemoveContext(Name.CStr());
        Context = nullptr;
    }

    ISurfaceDocument* LoadDocument(const FString& Path) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context || Path.IsEmpty())
            return nullptr;

        if (!SurfaceMarkupFrontend::IsXmlDocumentPath(Path))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Document '{}' does not use the Surface XML '.xml' format.",
                Path.CStr());
            return nullptr;
        }

        TArray<uint8_t> SourceBytes;
        if (!Manager.LoadFile(Path, SourceBytes) || SourceBytes.IsEmpty())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Could not read Surface XML document '{}'.",
                Path.CStr());
            return nullptr;
        }

        const std::string XmlSource(
            reinterpret_cast<const char*>(SourceBytes.GetData()),
            static_cast<std::size_t>(SourceBytes.Num()));
        if (XmlSource.find('\0') != std::string::npos)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Surface XML document '{}' contains a null byte.",
                Path.CStr());
            return nullptr;
        }

        FString BackendMarkup;
        if (!PrepareBackendMarkup(FString(XmlSource.c_str()), Path, BackendMarkup))
            return nullptr;

        Rml::ElementDocument* Document =
            Context->LoadDocumentFromMemory(BackendMarkup.CStr(), Path.CStr());
        if (!Document)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] The translated document '{}' could not be loaded by the content backend.",
                Path.CStr());
            return nullptr;
        }

        Documents.emplace_back(
            std::make_unique<FSurfaceDocumentImpl>(Manager, Document));
        return Documents.back().get();
    }

    ISurfaceDocument* LoadDocumentFromMemory(
        const FString& Xml,
        const FString& SourceName) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context || Xml.IsEmpty())
            return nullptr;

        FString BackendMarkup;
        if (!PrepareBackendMarkup(Xml, SourceName, BackendMarkup))
            return nullptr;

        Rml::ElementDocument* Document =
            Context->LoadDocumentFromMemory(BackendMarkup.CStr(), SourceName.CStr());
        if (!Document)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] The translated in-memory document '{}' could not be loaded by the content backend.",
                SourceName.CStr());
            return nullptr;
        }

        Documents.emplace_back(
            std::make_unique<FSurfaceDocumentImpl>(Manager, Document));
        return Documents.back().get();
    }

    void Resize(const FSurfaceCoordinateSpace& InCoordinateSpace) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context || !InCoordinateSpace.IsValid())
            return;
        CoordinateSpace = InCoordinateSpace;
        Context->SetDimensions(Rml::Vector2i(
            CoordinateSpace.LogicalSize.X, CoordinateSpace.LogicalSize.Y));
        Context->SetDensityIndependentPixelRatio(CoordinateSpace.DensityScale);
    }

    FSurfaceCoordinateSpace GetCoordinateSpace() const override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        return CoordinateSpace;
    }

    bool ProcessInputEvent(const FSurfaceInputEvent& Event) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context)
            return false;

        const bool bPointerEvent =
            Event.Type == ESurfaceInputEventType::PointerMove
            || Event.Type == ESurfaceInputEventType::PointerButtonDown
            || Event.Type == ESurfaceInputEventType::PointerButtonUp
            || Event.Type == ESurfaceInputEventType::PointerWheel
            || Event.Type == ESurfaceInputEventType::PointerLeave
            || Event.Type == ESurfaceInputEventType::PointerCancel;
        if (bPointerEvent && Event.PointerType != ESurfacePointerType::Mouse)
            return false;

        const int Modifiers = ToRmlModifiers(Event.Modifiers);
        switch (Event.Type)
        {
        case ESurfaceInputEventType::KeyDown:
        {
            const Rml::Input::KeyIdentifier Key = ToRmlKey(Event.Key);
            if (Key == Rml::Input::KI_UNKNOWN)
                return false;

            if (std::find(PressedKeys.begin(), PressedKeys.end(), Key) == PressedKeys.end())
                PressedKeys.emplace_back(Key);
            return !Context->ProcessKeyDown(Key, Modifiers);
        }
        case ESurfaceInputEventType::KeyUp:
        {
            const Rml::Input::KeyIdentifier Key = ToRmlKey(Event.Key);
            if (Key == Rml::Input::KI_UNKNOWN)
                return false;

            const auto PressedKey = std::find(PressedKeys.begin(), PressedKeys.end(), Key);
            if (PressedKey != PressedKeys.end())
                PressedKeys.erase(PressedKey);
            return !Context->ProcessKeyUp(Key, Modifiers);
        }
        case ESurfaceInputEventType::TextInput:
            if (Manager.TextInputHandler.CommitText(Event.Text))
                return true;
            return !Event.Text.IsEmpty()
                && !Context->ProcessTextInput(Rml::String(Event.Text.CStr()));
        case ESurfaceInputEventType::TextEditing:
            return Manager.TextInputHandler.ProcessTextEditing(
                Event.Text, Event.TextStart, Event.TextLength);
        case ESurfaceInputEventType::PointerMove:
            return !Context->ProcessMouseMove(
                static_cast<int>(Event.X),
                static_cast<int>(Event.Y),
                Modifiers);
        case ESurfaceInputEventType::PointerButtonDown:
        case ESurfaceInputEventType::PointerButtonUp:
        {
            // Update hover state before dispatching the button, but do not let
            // the hover/move result consume a distinct button event. A UI element
            // may react to pointer movement without owning clicks in that region.
            Context->ProcessMouseMove(
                static_cast<int>(Event.X),
                static_cast<int>(Event.Y),
                Modifiers);
            const int Button = ToRmlMouseButton(Event.Button);
            if (Button < 0)
                return false;

            if (Event.Type == ESurfaceInputEventType::PointerButtonDown)
            {
                if (std::find(PressedMouseButtons.begin(), PressedMouseButtons.end(), Button)
                    == PressedMouseButtons.end())
                {
                    PressedMouseButtons.emplace_back(Button);
                }
                return !Context->ProcessMouseButtonDown(Button, Modifiers);
            }

            const auto PressedButton = std::find(
                PressedMouseButtons.begin(), PressedMouseButtons.end(), Button);
            if (PressedButton != PressedMouseButtons.end())
                PressedMouseButtons.erase(PressedButton);
            return !Context->ProcessMouseButtonUp(Button, Modifiers);
        }
        case ESurfaceInputEventType::PointerWheel:
        {
            // Keep hover state synchronized, while basing routing solely on
            // whether the wheel event itself was consumed.
            Context->ProcessMouseMove(
                static_cast<int>(Event.X),
                static_cast<int>(Event.Y),
                Modifiers);
            // Application's positive Y means wheel-up; RmlUi's positive Y means down.
            const bool bWheelNotConsumed = Context->ProcessMouseWheel(
                Rml::Vector2f(Event.WheelX, -Event.WheelY),
                Modifiers);
            return !bWheelNotConsumed;
        }
        case ESurfaceInputEventType::PointerLeave:
            return !Context->ProcessMouseLeave();
        case ESurfaceInputEventType::FocusChanged:
            if (!Event.bFocused)
            {
                ReleasePressedInputState();
                Manager.TextInputHandler.CancelComposition();
                Context->ProcessMouseLeave();
            }
            return false;
        default:
            return false;
        }
    }

    bool Update() override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        return Context && Context->Update();
    }

    bool BuildDrawList(FSurfaceDrawList& DrawList) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context)
            return false;
        return Manager.BuildDrawList(*Context, DrawList);
    }

    bool IsPointerOverContent() const override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        // Use RmlUi's interaction test rather than treating every hovered
        // descendant as content. A full-window body may be transparent and
        // should pass input through when its RCSS pointer-events is disabled.
        return Context && Context->IsMouseInteracting();
    }

    bool HasKeyboardFocus() const override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        Rml::Element* FocusElement = Context ? Context->GetFocusElement() : nullptr;
        // A document itself is a valid focus owner (for Tab navigation); only
        // the context root represents the absence of a focused document/control.
        return FocusElement && FocusElement != Context->GetRootElement();
    }

    bool IsModal() const override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        for (const std::unique_ptr<FSurfaceDocumentImpl>& Document : Documents)
            if (Document && Document->IsVisible() && Document->IsModal())
                return true;
        return false;
    }

    void ClearKeyboardFocus() override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (Context)
        {
            ReleasePressedInputState();
            if (Rml::Element* FocusElement = Context->GetFocusElement())
                FocusElement->Blur();
        }
    }

    const FString& GetName() const override { return Name; }

private:
    void ReleasePressedInputState()
    {
        // Clear the tracked state before dispatching synthetic releases. A
        // release callback may re-enter the context or change focus.
        std::vector<int> MouseButtons = std::move(PressedMouseButtons);
        std::vector<Rml::Input::KeyIdentifier> Keys = std::move(PressedKeys);
        PressedMouseButtons.clear();
        PressedKeys.clear();

        for (auto It = MouseButtons.rbegin(); It != MouseButtons.rend(); ++It)
            Context->ProcessMouseButtonUp(*It, 0);
        for (auto It = Keys.rbegin(); It != Keys.rend(); ++It)
            Context->ProcessKeyUp(*It, 0);
    }

    bool PrepareBackendMarkup(
        const FString& Xml,
        const FString& SourceName,
        FString& OutBackendMarkup)
    {
        TArray<FString> StylesheetReferences;
        FString Error;
        if (!SurfaceMarkupFrontend::TranslateXmlDocument(
                Xml, OutBackendMarkup, StylesheetReferences, Error))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Invalid Surface XML document '{}': {}",
                SourceName.CStr(), Error.CStr());
            return false;
        }

        for (const FString& Reference : StylesheetReferences)
        {
            FString ResolvedPath;
            if (!SurfaceMarkupFrontend::ResolveStylesheetPath(
                    SourceName, Reference, ResolvedPath))
            {
                TELOS_LOG(LogCore, Error,
                    "[SurfaceCore] Stylesheet reference '{}' in '{}' is not a valid project-relative path.",
                    Reference.CStr(), SourceName.CStr());
                return false;
            }

            TArray<uint8_t> CssBytes;
            if (!Manager.LoadFile(ResolvedPath, CssBytes) || CssBytes.IsEmpty())
            {
                TELOS_LOG(LogCore, Error,
                    "[SurfaceCore] Could not read stylesheet '{}' referenced by '{}'.",
                    ResolvedPath.CStr(), SourceName.CStr());
                return false;
            }

            const std::string CssSource(
                reinterpret_cast<const char*>(CssBytes.GetData()),
                static_cast<std::size_t>(CssBytes.Num()));
            if (CssSource.find('\0') != std::string::npos)
            {
                TELOS_LOG(LogCore, Error,
                    "[SurfaceCore] Stylesheet '{}' contains a null byte.",
                    ResolvedPath.CStr());
                return false;
            }

            if (!SurfaceMarkupFrontend::ValidateCssStylesheet(
                    FString(CssSource.c_str()), Error))
            {
                TELOS_LOG(LogCore, Error,
                    "[SurfaceCore] Invalid Surface CSS stylesheet '{}': {}",
                    ResolvedPath.CStr(), Error.CStr());
                return false;
            }
        }
        return true;
    }

    friend class FRmlUISurfaceRuntimeBackend;
    friend class FSurfaceDocumentImpl;

    void InvalidateDocuments()
    {
        for (const std::unique_ptr<FSurfaceDocumentImpl>& Document : Documents)
            if (Document)
                Document->Invalidate();
    }

    FRmlUISurfaceRuntimeBackend& Manager;
    Rml::Context* Context = nullptr;
    FString Name;
    FSurfaceCoordinateSpace CoordinateSpace;
    std::vector<std::unique_ptr<FSurfaceDocumentImpl>> Documents;
    std::vector<Rml::Input::KeyIdentifier> PressedKeys;
    std::vector<int> PressedMouseButtons;
};

FSurfaceElementImpl::FSurfaceElementImpl(
    FRmlUISurfaceRuntimeBackend& InManager,
    FSurfaceDocumentImpl& InOwnerDocument,
    Rml::Element& InElement)
    : Manager(InManager)
    , OwnerDocument(InOwnerDocument)
    , Element(InElement.GetObserverPtr())
    , HandleState(std::make_shared<FSurfaceElementHandleState>())
{
    HandleState->Element = this;
}

FSurfaceElementImpl::~FSurfaceElementImpl()
{
    if (HandleState)
        HandleState->Element = nullptr;
}

FSurfaceElementHandle FSurfaceElementImpl::GetHandle() const
{
    return FSurfaceElementHandle(HandleState);
}

bool FSurfaceElementImpl::IsValid() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return OwnerDocument.IsValid() && Element.get() != nullptr;
}

FString FSurfaceElementImpl::GetId() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element ? FString(Element->GetId().c_str()) : FString();
}

FString FSurfaceElementImpl::GetTagName() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element ? FString(Element->GetTagName().c_str()) : FString();
}

FSurfaceElementLayout FSurfaceElementImpl::GetLayout() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    FSurfaceElementLayout Result;
    Rml::Element* NativeElement = Element.get();
    if (!NativeElement)
        return Result;

    Result.AbsolutePosition = FVector2f(
        NativeElement->GetAbsoluteLeft(), NativeElement->GetAbsoluteTop());
    Result.BorderSize = FVector2f(
        NativeElement->GetOffsetWidth(), NativeElement->GetOffsetHeight());
    Result.ClientSize = FVector2f(
        NativeElement->GetClientWidth(), NativeElement->GetClientHeight());
    Result.ScrollPosition = FVector2f(
        NativeElement->GetScrollLeft(), NativeElement->GetScrollTop());
    Result.ScrollExtent = FVector2f(
        NativeElement->GetScrollWidth(), NativeElement->GetScrollHeight());
    Result.bHasLayout = NativeElement->GetNumBoxes() > 0;
    Result.bVisible = NativeElement->IsVisible(true);
    return Result;
}

bool FSurfaceElementImpl::IsPointInside(const FVector2f& ContextPoint) const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element && Element->IsPointWithinElement(
        Rml::Vector2f(ContextPoint.X, ContextPoint.Y));
}

bool FSurfaceElementImpl::SetStyleProperty(
    const FString& Name,
    const FString& Value)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element || Name.IsEmpty() || Value.IsEmpty())
        return false;

    // Keep programmatic style updates inside the same allowlisted CSS profile
    // as parsed XML stylesheets and inline style attributes.
    const std::string PropertyName(Name.CStr());
    const std::string PropertyValue(Value.CStr());
    if (PropertyName.find_first_of(":;{}") != std::string::npos
        || PropertyValue.find(';') != std::string::npos)
    {
        return false;
    }

    const std::string Declaration = PropertyName + ":" + PropertyValue;
    FString ValidationError;
    if (!SurfaceMarkupFrontend::ValidateInlineStyle(
            FString(Declaration.c_str()), ValidationError))
    {
        TELOS_LOG(LogCore, Warning,
            "[SurfaceCore] Rejected element style property '{}': {}",
            Name.CStr(), ValidationError.CStr());
        return false;
    }

    return Element->SetProperty(Name.CStr(), Value.CStr());
}

void FSurfaceElementImpl::RemoveStyleProperty(const FString& Name)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Element && !Name.IsEmpty())
        Element->RemoveProperty(Name.CStr());
}

void FSurfaceElementImpl::SetScrollPosition(const FVector2f& Position)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element)
        return;
    Element->SetScrollLeft(Position.X);
    Element->SetScrollTop(Position.Y);
}

namespace
{
    void AppendTextContent(Rml::Element& Element, Rml::String& OutText)
    {
        if (Rml::ElementText* TextElement = dynamic_cast<Rml::ElementText*>(&Element))
        {
            OutText += TextElement->GetText();
            return;
        }

        const int ChildCount = Element.GetNumChildren();
        for (int Index = 0; Index < ChildCount; ++Index)
        {
            if (Rml::Element* Child = Element.GetChild(Index))
                AppendTextContent(*Child, OutText);
        }
    }
}

FString FSurfaceElementImpl::GetTextContent() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element)
        return FString();

    Rml::String Text;
    AppendTextContent(*Element.get(), Text);
    return FString(Text.c_str());
}

void FSurfaceElementImpl::SetTextContent(const FString& Text)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element)
        return;

    if (Rml::ElementText* TextElement = dynamic_cast<Rml::ElementText*>(Element.get()))
    {
        TextElement->SetText(Text.CStr());
        return;
    }

    Rml::ElementPtr NewTextNode;
    if (!Text.IsEmpty())
    {
        NewTextNode = OwnerDocument.CreateNativeTextNode(Text);
        if (!NewTextNode)
            return;
    }

    while (Element->GetNumChildren() > 0)
    {
        Rml::Element* Child = Element->GetChild(0);
        Rml::ElementPtr RemovedChild = Element->RemoveChild(Child);
        if (!RemovedChild)
            break;
    }
    OwnerDocument.PruneDetachedEventListeners();

    if (NewTextNode)
        Element->AppendChild(std::move(NewTextNode));
}

bool FSurfaceElementImpl::HasAttribute(const FString& Name) const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element && Element->HasAttribute(Name.CStr());
}

FString FSurfaceElementImpl::GetAttribute(const FString& Name) const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element
        ? FString(Element->GetAttribute(Name.CStr(), Rml::String()).c_str())
        : FString();
}

void FSurfaceElementImpl::SetAttribute(
    const FString& Name,
    const FString& Value)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Element)
        Element->SetAttribute(Name.CStr(), Value.CStr());
}

void FSurfaceElementImpl::RemoveAttribute(const FString& Name)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Element)
        Element->RemoveAttribute(Name.CStr());
}

FString FSurfaceElementImpl::GetClassNames() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element ? FString(Element->GetClassNames().c_str()) : FString();
}

void FSurfaceElementImpl::SetClassNames(const FString& Names)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Element)
        Element->SetClassNames(Names.CStr());
}

void FSurfaceElementImpl::SetClass(const FString& Name, bool bEnabled)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Element)
        Element->SetClass(Name.CStr(), bEnabled);
}

bool FSurfaceElementImpl::IsClassSet(const FString& Name) const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element && Element->IsClassSet(Name.CStr());
}

void FSurfaceElementImpl::SetPseudoClass(
    const FString& Name,
    bool bEnabled)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Element)
        Element->SetPseudoClass(Name.CStr(), bEnabled);
}

bool FSurfaceElementImpl::Focus(bool bFocusVisible)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element && Element->Focus(bFocusVisible);
}

void FSurfaceElementImpl::Blur()
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Element)
        Element->Blur();
}

FSurfaceEventListenerImpl::FSurfaceEventListenerImpl(
    FSurfaceDocumentImpl& InOwnerDocument,
    Rml::Element& InTarget,
    FSurfaceEventSubscriptionId InSubscriptionId,
    const FString& InEventType,
    FSurfaceEventCallback InCallback,
    bool bInCapture)
    : OwnerDocument(InOwnerDocument)
    , Target(InTarget.GetObserverPtr())
    , SubscriptionId(InSubscriptionId)
    , EventType(InEventType.CStr())
    , Callback(eastl::move(InCallback))
    , bCapture(bInCapture)
{
}

void FSurfaceEventListenerImpl::ProcessEvent(Rml::Event& Event)
{
    // Keep the listener alive if its callback unsubscribes itself.
    const std::shared_ptr<FSurfaceEventListenerImpl> KeepAlive = shared_from_this();
    const FSurfaceEventCallback CallbackToInvoke = Callback;
    if (!bActive || !CallbackToInvoke)
        return;

    FSurfaceEvent SurfaceEvent;
    SurfaceEvent.Type = FString(Event.GetType().c_str());
    SurfaceEvent.TargetElement = OwnerDocument.WrapElement(Event.GetTargetElement());
    SurfaceEvent.CurrentElement = OwnerDocument.WrapElement(Event.GetCurrentElement());
    CallbackToInvoke(SurfaceEvent);

    if (SurfaceEvent.bStopImmediatePropagation)
        Event.StopImmediatePropagation();
    else if (SurfaceEvent.bStopPropagation)
        Event.StopPropagation();
}

void FSurfaceEventListenerImpl::OnAttach(Rml::Element* Element)
{
    if (Target.get() == Element)
        bAttached = true;
}

void FSurfaceEventListenerImpl::OnDetach(Rml::Element* Element)
{
    if (Target.get() == Element)
    {
        bAttached = false;
        Deactivate();
    }
}

FSurfaceEventSubscriptionId FSurfaceElementImpl::AddEventListener(
    const FString& EventType,
    FSurfaceEventCallback Callback,
    bool bCapture)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element
        ? OwnerDocument.AddEventListener(*Element.get(), EventType, eastl::move(Callback), bCapture)
        : InvalidSurfaceEventSubscriptionId;
}

bool FSurfaceElementImpl::RemoveEventListener(
    FSurfaceEventSubscriptionId SubscriptionId)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return OwnerDocument.RemoveEventListener(SubscriptionId);
}

ISurfaceElement* FSurfaceElementImpl::GetElementById(const FString& Id)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    Rml::Element* NativeElement = Element
        ? Element->GetElementById(Id.CStr()) : nullptr;
    return OwnerDocument.WrapElement(NativeElement);
}

ISurfaceElement* FSurfaceElementImpl::QuerySelector(const FString& Selector)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    Rml::Element* NativeElement = Element
        ? Element->QuerySelector(Selector.CStr()) : nullptr;
    return OwnerDocument.WrapElement(NativeElement);
}

void FSurfaceElementImpl::QuerySelectorAll(
    const FString& Selector,
    TArray<ISurfaceElement*>& OutElements)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    OutElements.Empty();
    if (!Element || Selector.IsEmpty())
        return;

    Rml::ElementList NativeElements;
    Element->QuerySelectorAll(NativeElements, Selector.CStr());
    for (Rml::Element* NativeElement : NativeElements)
        if (ISurfaceElement* Handle = OwnerDocument.WrapElement(NativeElement))
            OutElements.Add(Handle);
}

bool FSurfaceElementImpl::AppendChild(ISurfaceElement& Child)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element || Element->GetTagName() == "#text")
        return false;

    FSurfaceElementImpl* ChildImpl = dynamic_cast<FSurfaceElementImpl*>(&Child);
    if (!ChildImpl || &ChildImpl->OwnerDocument != &OwnerDocument)
        return false;

    Rml::Element* NativeChild = ChildImpl->Element.get();
    if (!NativeChild || OwnerDocument.IsDocumentRoot(NativeChild))
        return false;

    for (Rml::Element* Ancestor = Element.get(); Ancestor; Ancestor = Ancestor->GetParentNode())
        if (Ancestor == NativeChild)
            return false;

    Rml::ElementPtr OwnedChild = OwnerDocument.DetachElement(NativeChild);
    if (!OwnedChild)
        return false;

    return Element->AppendChild(std::move(OwnedChild)) == NativeChild;
}

bool FSurfaceElementImpl::InsertChild(ISurfaceElement& Child, int32 Index)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element || Element->GetTagName() == "#text")
        return false;

    FSurfaceElementImpl* ChildImpl = dynamic_cast<FSurfaceElementImpl*>(&Child);
    if (!ChildImpl || &ChildImpl->OwnerDocument != &OwnerDocument)
        return false;

    Rml::Element* NativeChild = ChildImpl->Element.get();
    if (!NativeChild || OwnerDocument.IsDocumentRoot(NativeChild))
        return false;

    int32 ChildCount = Element->GetNumChildren();
    if (Index < 0 || Index > ChildCount)
        return false;

    for (Rml::Element* Ancestor = Element.get(); Ancestor; Ancestor = Ancestor->GetParentNode())
        if (Ancestor == NativeChild)
            return false;

    const bool bMovingWithinParent = NativeChild->GetParentNode() == Element.get();
    Rml::ElementPtr OwnedChild = OwnerDocument.DetachElement(NativeChild);
    if (!OwnedChild)
        return false;

    ChildCount = Element->GetNumChildren();
    // A same-parent move can reduce the maximum insertion position by one.
    // Interpret Index as the final child position, so moving to the end clamps
    // to the last valid position after the existing child has been detached.
    if (Index > ChildCount)
    {
        if (!bMovingWithinParent)
            return false;
        Index = ChildCount;
    }
    if (Index == ChildCount)
        return Element->AppendChild(std::move(OwnedChild)) == NativeChild;

    Rml::Element* Adjacent = Element->GetChild(Index);
    return Element->InsertBefore(std::move(OwnedChild), Adjacent) == NativeChild;
}

bool FSurfaceElementImpl::RemoveChild(ISurfaceElement& Child)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element)
        return false;

    FSurfaceElementImpl* ChildImpl = dynamic_cast<FSurfaceElementImpl*>(&Child);
    if (!ChildImpl || &ChildImpl->OwnerDocument != &OwnerDocument)
        return false;

    Rml::Element* NativeChild = ChildImpl->Element.get();
    if (!NativeChild || NativeChild->GetParentNode() != Element.get())
        return false;

    Rml::ElementPtr RemovedChild = Element->RemoveChild(NativeChild);
    if (!RemovedChild)
        return false;

    RemovedChild.reset();
    OwnerDocument.PruneDetachedEventListeners();
    return true;
}

ISurfaceElement* FSurfaceElementImpl::GetParentElement()
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return OwnerDocument.WrapElement(Element ? Element->GetParentNode() : nullptr);
}

int32 FSurfaceElementImpl::GetChildCount() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Element ? Element->GetNumChildren() : 0;
}

ISurfaceElement* FSurfaceElementImpl::GetChild(int32 Index)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Element || Index < 0 || Index >= Element->GetNumChildren())
        return nullptr;
    return OwnerDocument.WrapElement(Element->GetChild(Index));
}

bool FSurfaceDocumentImpl::IsValid() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Document != nullptr;
}

ISurfaceElement* FSurfaceDocumentImpl::GetRootElement()
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return WrapElement(Document);
}

ISurfaceElement* FSurfaceDocumentImpl::CreateElement(const FString& TagName)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Document || TagName.IsEmpty())
        return nullptr;

    Rml::ElementPtr NewElement = Document->CreateElement(TagName.CStr());
    if (!NewElement)
        return nullptr;

    Rml::Element* NativeElement = NewElement.get();
    DetachedElements.emplace_back(std::move(NewElement));
    return WrapElement(NativeElement);
}

ISurfaceElement* FSurfaceDocumentImpl::CreateTextNode(const FString& Text)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Document)
        return nullptr;

    Rml::ElementPtr NewElement = Document->CreateTextNode(Text.CStr());
    if (!NewElement)
        return nullptr;

    Rml::Element* NativeElement = NewElement.get();
    DetachedElements.emplace_back(std::move(NewElement));
    return WrapElement(NativeElement);
}

ISurfaceElement* FSurfaceDocumentImpl::GetElementById(const FString& Id)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return WrapElement(Document ? Document->GetElementById(Id.CStr()) : nullptr);
}

ISurfaceElement* FSurfaceDocumentImpl::QuerySelector(const FString& Selector)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return WrapElement(Document ? Document->QuerySelector(Selector.CStr()) : nullptr);
}

void FSurfaceDocumentImpl::QuerySelectorAll(
    const FString& Selector,
    TArray<ISurfaceElement*>& OutElements)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    OutElements.Empty();
    if (!Document || Selector.IsEmpty())
        return;

    Rml::ElementList NativeElements;
    Document->QuerySelectorAll(NativeElements, Selector.CStr());
    for (Rml::Element* NativeElement : NativeElements)
        if (ISurfaceElement* Handle = WrapElement(NativeElement))
            OutElements.Add(Handle);
}

bool FSurfaceDocumentImpl::IsVisible() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Document && Document->IsVisible();
}

FString FSurfaceDocumentImpl::GetTitle() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Document ? FString(Document->GetTitle().c_str()) : FString();
}

void FSurfaceDocumentImpl::Show(bool bModal)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Document)
        Document->Show(bModal ? Rml::ModalFlag::Modal : Rml::ModalFlag::None);
}

void FSurfaceDocumentImpl::Hide()
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Document)
        Document->Hide();
}

void FSurfaceDocumentImpl::Close()
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Document)
        return;
    DetachEventListeners();
    DetachedElements.clear();
    Document->Close();
    Document = nullptr;
}

ISurfaceContext* FRmlUISurfaceRuntimeBackend::CreateContext(const FSurfaceContextDesc& Desc)
{
    std::lock_guard<std::recursive_mutex> Lock(Mutex);
    if (!bInitialized || Desc.Name.IsEmpty()
        || !Desc.CoordinateSpace.IsValid())
    {
        return nullptr;
    }

    for (const std::unique_ptr<FSurfaceContextImpl>& Existing : Contexts)
        if (Existing && Existing->Name == Desc.Name)
            return nullptr;

    Rml::Context* Context = Rml::CreateContext(
        Desc.Name.CStr(),
        Rml::Vector2i(Desc.CoordinateSpace.LogicalSize.X, Desc.CoordinateSpace.LogicalSize.Y),
        static_cast<Rml::RenderInterface*>(Renderer.GetInterface()),
        Rml::GetTextInputHandler());
    if (!Context)
        return nullptr;

    Context->SetDensityIndependentPixelRatio(Desc.CoordinateSpace.DensityScale);

    Contexts.emplace_back(std::make_unique<FSurfaceContextImpl>(
        *this, *Context, Desc.Name, Desc.CoordinateSpace));
    return Contexts.back().get();
}

FRmlUISurfaceRuntimeBackend::~FRmlUISurfaceRuntimeBackend()
{
    Shutdown();
}

void FRmlUISurfaceRuntimeBackend::Shutdown()
{
    std::lock_guard<std::recursive_mutex> Lock(Mutex);
    if (!bInitialized)
    {
        ResourceProvider = nullptr;
        Renderer.SetResourceProvider(nullptr);
        FileInterface.SetResourceProvider(nullptr);
        PlatformServices = nullptr;
        SystemInterface.SetPlatformServices(nullptr);
        return;
    }

    while (!Contexts.empty())
    {
        if (DestroyContextUnlocked(*Contexts.back()))
            continue;

        TELOS_LOG(LogCore, Warning,
            "[SurfaceCore] RmlUi refused to remove context '{}'; it will be released by Rml::Shutdown().",
            Contexts.back()->GetName().CStr());
        Contexts.back()->InvalidateDocuments();
        Contexts.back()->Context = nullptr;
        Contexts.pop_back();
    }

    // Keep interfaces alive until RmlUi has released its global objects.
    Rml::Shutdown();
    Rml::SetRenderInterface(nullptr);
    Rml::SetFileInterface(nullptr);
    Rml::SetSystemInterface(nullptr);
    Rml::SetTextInputHandler(nullptr);

    if (GActiveManager == this)
        GActiveManager = nullptr;

    ResourceProvider = nullptr;
    Renderer.SetResourceProvider(nullptr);
    FileInterface.SetResourceProvider(nullptr);
    PlatformServices = nullptr;
    SystemInterface.SetPlatformServices(nullptr);
    bInitialized = false;
}

bool FRmlUISurfaceRuntimeBackend::DestroyContextUnlocked(FSurfaceContextImpl& Context)
{
    for (auto It = Contexts.begin(); It != Contexts.end(); ++It)
    {
        if (It->get() != &Context)
            continue;

        const bool bRemoved = !Context.Context || !bInitialized
            || Rml::RemoveContext(Context.Name.CStr());
        if (!bRemoved)
            return false;

        Context.InvalidateDocuments();
        Context.Context = nullptr;
        Contexts.erase(It);
        return true;
    }
    return false;
}

bool FRmlUISurfaceRuntimeBackend::DestroyContext(ISurfaceContext& Context)
{
    std::lock_guard<std::recursive_mutex> Lock(Mutex);
    FSurfaceContextImpl* Implementation = dynamic_cast<FSurfaceContextImpl*>(&Context);
    return Implementation && DestroyContextUnlocked(*Implementation);
}

TUniquePtr<ISurfaceRuntimeBackend> CreateRmlUISurfaceRuntimeBackend()
{
    return TUniquePtr<ISurfaceRuntimeBackend>(new FRmlUISurfaceRuntimeBackend());
}
