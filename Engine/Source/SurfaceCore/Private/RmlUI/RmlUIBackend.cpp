#include "UI/UIManager.h"

#include "Core.h"
#include "RmlUI/RmlUISystemInterfaces.h"
#include "RmlUI/RmlUIRenderInterface.h"
#include "UI/UIDocument.h"
#include "UI/UIResourceProvider.h"

#include <RmlUi/Core.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <vector>

namespace
{
    class FUIManagerImpl;
    class FUIContextImpl;

    Rml::Input::KeyIdentifier ToRmlKey(EKey Key)
    {
        const uint16_t Value = static_cast<uint16_t>(Key);
        const uint16_t FirstLetter = static_cast<uint16_t>(EKey::A);
        const uint16_t FirstDigit = static_cast<uint16_t>(EKey::Num0);
        const uint16_t FirstFunction = static_cast<uint16_t>(EKey::F1);
        const uint16_t FirstNumpad = static_cast<uint16_t>(EKey::Numpad0);

        if (Value >= FirstLetter && Value <= static_cast<uint16_t>(EKey::Z))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_A) + Value - FirstLetter);
        if (Value >= FirstDigit && Value <= static_cast<uint16_t>(EKey::Num9))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_0) + Value - FirstDigit);
        if (Value >= FirstFunction && Value <= static_cast<uint16_t>(EKey::F12))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_F1) + Value - FirstFunction);
        if (Value >= FirstNumpad && Value <= static_cast<uint16_t>(EKey::Numpad9))
            return static_cast<Rml::Input::KeyIdentifier>(
                static_cast<uint16_t>(Rml::Input::KI_NUMPAD0) + Value - FirstNumpad);

        switch (Key)
        {
        case EKey::Space: return Rml::Input::KI_SPACE;
        case EKey::Minus: return Rml::Input::KI_OEM_MINUS;
        case EKey::Equals: return Rml::Input::KI_OEM_PLUS;
        case EKey::LeftBracket: return Rml::Input::KI_OEM_4;
        case EKey::RightBracket: return Rml::Input::KI_OEM_6;
        case EKey::Backslash: return Rml::Input::KI_OEM_5;
        case EKey::Semicolon: return Rml::Input::KI_OEM_1;
        case EKey::Apostrophe: return Rml::Input::KI_OEM_7;
        case EKey::Grave: return Rml::Input::KI_OEM_3;
        case EKey::Comma: return Rml::Input::KI_OEM_COMMA;
        case EKey::Period: return Rml::Input::KI_OEM_PERIOD;
        case EKey::Slash: return Rml::Input::KI_OEM_2;
        case EKey::Backspace: return Rml::Input::KI_BACK;
        case EKey::Tab: return Rml::Input::KI_TAB;
        case EKey::Enter: return Rml::Input::KI_RETURN;
        case EKey::Escape: return Rml::Input::KI_ESCAPE;
        case EKey::PageUp: return Rml::Input::KI_PRIOR;
        case EKey::PageDown: return Rml::Input::KI_NEXT;
        case EKey::End: return Rml::Input::KI_END;
        case EKey::Home: return Rml::Input::KI_HOME;
        case EKey::Left: return Rml::Input::KI_LEFT;
        case EKey::Up: return Rml::Input::KI_UP;
        case EKey::Right: return Rml::Input::KI_RIGHT;
        case EKey::Down: return Rml::Input::KI_DOWN;
        case EKey::Insert: return Rml::Input::KI_INSERT;
        case EKey::Delete: return Rml::Input::KI_DELETE;
        case EKey::Pause: return Rml::Input::KI_PAUSE;
        case EKey::CapsLock: return Rml::Input::KI_CAPITAL;
        case EKey::NumLock: return Rml::Input::KI_NUMLOCK;
        case EKey::ScrollLock: return Rml::Input::KI_SCROLL;
        case EKey::PrintScreen: return Rml::Input::KI_SNAPSHOT;
        case EKey::Menu: return Rml::Input::KI_APPS;
        case EKey::LeftShift: return Rml::Input::KI_LSHIFT;
        case EKey::RightShift: return Rml::Input::KI_RSHIFT;
        case EKey::LeftControl: return Rml::Input::KI_LCONTROL;
        case EKey::RightControl: return Rml::Input::KI_RCONTROL;
        case EKey::LeftAlt: return Rml::Input::KI_LMENU;
        case EKey::RightAlt: return Rml::Input::KI_RMENU;
        case EKey::LeftSuper: return Rml::Input::KI_LWIN;
        case EKey::RightSuper: return Rml::Input::KI_RWIN;
        case EKey::NumpadDivide: return Rml::Input::KI_DIVIDE;
        case EKey::NumpadMultiply: return Rml::Input::KI_MULTIPLY;
        case EKey::NumpadMinus: return Rml::Input::KI_SUBTRACT;
        case EKey::NumpadPlus: return Rml::Input::KI_ADD;
        case EKey::NumpadEnter: return Rml::Input::KI_NUMPADENTER;
        case EKey::NumpadPeriod: return Rml::Input::KI_DECIMAL;
        default: return Rml::Input::KI_UNKNOWN;
        }
    }

    int ToRmlModifiers(EKeyModifier Modifiers)
    {
        int Result = 0;
        if (HasModifier(Modifiers, EKeyModifier::Control))
            Result |= Rml::Input::KM_CTRL;
        if (HasModifier(Modifiers, EKeyModifier::Shift))
            Result |= Rml::Input::KM_SHIFT;
        if (HasModifier(Modifiers, EKeyModifier::Alt))
            Result |= Rml::Input::KM_ALT;
        if (HasModifier(Modifiers, EKeyModifier::Super))
            Result |= Rml::Input::KM_META;
        if (HasModifier(Modifiers, EKeyModifier::CapsLock))
            Result |= Rml::Input::KM_CAPSLOCK;
        if (HasModifier(Modifiers, EKeyModifier::NumLock))
            Result |= Rml::Input::KM_NUMLOCK;
        return Result;
    }

    int ToRmlMouseButton(EMouseButton Button)
    {
        switch (Button)
        {
        case EMouseButton::Left: return 0;
        case EMouseButton::Right: return 1;
        case EMouseButton::Middle: return 2;
        default: return -1;
        }
    }
}

class FUIDocumentImpl final : public IUIDocument
{
public:
    FUIDocumentImpl(
        FUIManagerImpl& InManager,
        Rml::ElementDocument* InDocument)
        : Manager(InManager), Document(InDocument)
    {
    }

    bool IsValid() const override;
    bool IsVisible() const override;
    FString GetTitle() const override;
    void Show(bool bModal) override;
    void Hide() override;
    void Close() override;

    void Invalidate()
    {
        Document = nullptr;
    }

private:
    FUIManagerImpl& Manager;
    Rml::ElementDocument* Document = nullptr;
};

class FUIManagerImpl
{
public:
    ~FUIManagerImpl();

    bool Initialize(FRenderDevice& InDevice, IShaderProgramFactory& ShaderPrograms)
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        if (bInitialized)
            return true;
        if (GActiveManager && GActiveManager != this)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] RmlUi is process-global; another FUIManager already owns its runtime.");
            return false;
        }
        if (!InDevice.IsInitialized())
            return false;

        Device = &InDevice;
        if (!Renderer.Initialize(InDevice, ShaderPrograms))
        {
            Device = nullptr;
            return false;
        }

        Renderer.SetResourceProvider(ResourceProvider);
        FileInterface.SetResourceProvider(ResourceProvider);
        Rml::SetSystemInterface(&SystemInterface);
        Rml::SetFileInterface(&FileInterface);
        Rml::SetRenderInterface(&Renderer);
        if (!Rml::Initialise())
        {
            Rml::SetRenderInterface(nullptr);
            Rml::SetFileInterface(nullptr);
            Rml::SetSystemInterface(nullptr);
            Renderer.Shutdown();
            Device = nullptr;
            TELOS_LOG(LogCore, Error, "[SurfaceCore] RmlUi initialization failed.");
            return false;
        }

        GActiveManager = this;
        bInitialized = true;
        return true;
    }

    void Shutdown();

    bool IsInitialized() const
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        return bInitialized;
    }

    IUIContext* CreateContext(const FUIContextDesc& Desc);
    bool DestroyContext(IUIContext& Context);

    void SetResourceProvider(IUIResourceProvider* Provider)
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        ResourceProvider = Provider;
        Renderer.SetResourceProvider(Provider);
        FileInterface.SetResourceProvider(Provider);
    }

    bool LoadFontFace(const FString& Path, bool bFallback)
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        return bInitialized && !Path.IsEmpty()
            && Rml::LoadFontFace(Path.CStr(), bFallback);
    }

    bool RenderContext(Rml::Context& Context, const FUIRenderContext& RenderContext)
    {
        std::lock_guard<std::recursive_mutex> Lock(Mutex);
        if (!bInitialized || !Renderer.BeginRender(RenderContext))
            return false;
        const bool bRendered = Context.Render();
        Renderer.EndRender();
        return bRendered;
    }

    std::recursive_mutex Mutex;
    FRmlUISystemInterface SystemInterface;
    FRmlUIFileInterface FileInterface;
    FRmlUIRenderInterface Renderer;

private:
    friend class FUIContextImpl;
    friend class FUIDocumentImpl;

    bool DestroyContextUnlocked(FUIContextImpl& Context);

    FRenderDevice* Device = nullptr;
    IUIResourceProvider* ResourceProvider = nullptr;
    std::vector<std::unique_ptr<FUIContextImpl>> Contexts;
    bool bInitialized = false;
    static FUIManagerImpl* GActiveManager;
};

FUIManagerImpl* FUIManagerImpl::GActiveManager = nullptr;

class FUIContextImpl final : public IUIContext
{
public:
    FUIContextImpl(
        FUIManagerImpl& InManager,
        Rml::Context& InContext,
        const FString& InName)
        : Manager(InManager), Context(&InContext), Name(InName)
    {
    }

    ~FUIContextImpl() override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        InvalidateDocuments();
        if (Context && Manager.bInitialized)
            Rml::RemoveContext(Name.CStr());
        Context = nullptr;
    }

    IUIDocument* LoadDocument(const FString& Path) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context || Path.IsEmpty())
            return nullptr;

        Rml::ElementDocument* Document = Context->LoadDocument(Path.CStr());
        if (!Document)
            return nullptr;

        Documents.emplace_back(
            std::make_unique<FUIDocumentImpl>(Manager, Document));
        return Documents.back().get();
    }

    IUIDocument* LoadDocumentFromMemory(
        const FString& Markup,
        const FString& SourceName) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context || Markup.IsEmpty())
            return nullptr;

        Rml::ElementDocument* Document =
            Context->LoadDocumentFromMemory(Markup.CStr(), SourceName.CStr());
        if (!Document)
            return nullptr;

        Documents.emplace_back(
            std::make_unique<FUIDocumentImpl>(Manager, Document));
        return Documents.back().get();
    }

    void Resize(const FIntPoint& Size, float DensityScale) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context || Size.X <= 0 || Size.Y <= 0)
            return;
        Context->SetDimensions(Rml::Vector2i(Size.X, Size.Y));
        Context->SetDensityIndependentPixelRatio(
            DensityScale > 0.0f ? DensityScale : 1.0f);
    }

    bool ProcessInputEvent(const FApplicationEvent& Event) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context)
            return false;

        const int Modifiers = ToRmlModifiers(Event.Modifiers);
        switch (Event.Type)
        {
        case EApplicationEventType::KeyDown:
        {
            const Rml::Input::KeyIdentifier Key = ToRmlKey(Event.Key);
            return Key != Rml::Input::KI_UNKNOWN
                && !Context->ProcessKeyDown(Key, Modifiers);
        }
        case EApplicationEventType::KeyUp:
        {
            const Rml::Input::KeyIdentifier Key = ToRmlKey(Event.Key);
            return Key != Rml::Input::KI_UNKNOWN
                && !Context->ProcessKeyUp(Key, Modifiers);
        }
        case EApplicationEventType::TextInput:
            return !Event.Text.IsEmpty()
                && !Context->ProcessTextInput(Rml::String(Event.Text.CStr()));
        case EApplicationEventType::TextEditing:
            // RmlUi receives committed UTF-8 through ProcessTextInput. Keep IME
            // composition from leaking into gameplay while a UI element owns focus.
            return Context->GetFocusElement() != nullptr;
        case EApplicationEventType::MouseMove:
            return !Context->ProcessMouseMove(
                static_cast<int>(Event.MouseX),
                static_cast<int>(Event.MouseY),
                Modifiers);
        case EApplicationEventType::MouseButtonDown:
        case EApplicationEventType::MouseButtonUp:
        {
            const bool bMoveNotConsumed = Context->ProcessMouseMove(
                static_cast<int>(Event.MouseX),
                static_cast<int>(Event.MouseY),
                Modifiers);
            const int Button = ToRmlMouseButton(Event.Button);
            if (Button < 0)
                return !bMoveNotConsumed;

            const bool bButtonNotConsumed = Event.Type == EApplicationEventType::MouseButtonDown
                ? Context->ProcessMouseButtonDown(Button, Modifiers)
                : Context->ProcessMouseButtonUp(Button, Modifiers);
            return !bMoveNotConsumed || !bButtonNotConsumed;
        }
        case EApplicationEventType::MouseWheel:
        {
            const bool bMoveNotConsumed = Context->ProcessMouseMove(
                static_cast<int>(Event.MouseX),
                static_cast<int>(Event.MouseY),
                Modifiers);
            // Application's positive Y means wheel-up; RmlUi's positive Y means down.
            const bool bWheelNotConsumed = Context->ProcessMouseWheel(
                Rml::Vector2f(Event.WheelX, -Event.WheelY),
                Modifiers);
            return !bMoveNotConsumed || !bWheelNotConsumed;
        }
        case EApplicationEventType::MouseLeft:
            return !Context->ProcessMouseLeave();
        case EApplicationEventType::WindowFocusChanged:
            if (!Event.bFocused)
                Context->ProcessMouseLeave();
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

    bool Render(const FUIRenderContext& RenderContext) override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        if (!Context)
            return false;
        return Manager.RenderContext(*Context, RenderContext);
    }

    bool IsPointerOverUI() const override
    {
        std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
        return Context && Context->GetHoverElement() != nullptr;
    }

    const FString& GetName() const override { return Name; }

private:
    friend class FUIManagerImpl;
    friend class FUIDocumentImpl;

    void InvalidateDocuments()
    {
        for (const std::unique_ptr<FUIDocumentImpl>& Document : Documents)
            if (Document)
                Document->Invalidate();
    }

    FUIManagerImpl& Manager;
    Rml::Context* Context = nullptr;
    FString Name;
    std::vector<std::unique_ptr<FUIDocumentImpl>> Documents;
};

bool FUIDocumentImpl::IsValid() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Document != nullptr;
}

bool FUIDocumentImpl::IsVisible() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Document && Document->IsVisible();
}

FString FUIDocumentImpl::GetTitle() const
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    return Document ? FString(Document->GetTitle().c_str()) : FString();
}

void FUIDocumentImpl::Show(bool bModal)
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Document)
        Document->Show(bModal ? Rml::ModalFlag::Modal : Rml::ModalFlag::None);
}

void FUIDocumentImpl::Hide()
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (Document)
        Document->Hide();
}

void FUIDocumentImpl::Close()
{
    std::lock_guard<std::recursive_mutex> Lock(Manager.Mutex);
    if (!Document)
        return;
    Document->Close();
    Document = nullptr;
}

IUIContext* FUIManagerImpl::CreateContext(const FUIContextDesc& Desc)
{
    std::lock_guard<std::recursive_mutex> Lock(Mutex);
    if (!bInitialized || Desc.Name.IsEmpty()
        || Desc.Size.X <= 0 || Desc.Size.Y <= 0)
    {
        return nullptr;
    }

    for (const std::unique_ptr<FUIContextImpl>& Existing : Contexts)
        if (Existing && Existing->Name == Desc.Name)
            return nullptr;

    Rml::Context* Context = Rml::CreateContext(
        Desc.Name.CStr(),
        Rml::Vector2i(Desc.Size.X, Desc.Size.Y),
        &Renderer,
        Rml::GetTextInputHandler());
    if (!Context)
        return nullptr;

    Context->SetDensityIndependentPixelRatio(
        Desc.DensityScale > 0.0f ? Desc.DensityScale : 1.0f);

    Contexts.emplace_back(
        std::make_unique<FUIContextImpl>(*this, *Context, Desc.Name));
    return Contexts.back().get();
}

FUIManagerImpl::~FUIManagerImpl()
{
    Shutdown();
}

void FUIManagerImpl::Shutdown()
{
    std::lock_guard<std::recursive_mutex> Lock(Mutex);
    if (!bInitialized)
    {
        Renderer.Shutdown();
        return;
    }

    // Retire graphics submissions before RmlUi releases compiled geometry and textures.
    if (Device && Device->IsInitialized())
        Device->WaitIdle();

    while (!Contexts.empty())
    {
        if (DestroyContextUnlocked(*Contexts.back()))
            continue;

        TELOS_LOG(LogCore, Warning,
            "[SurfaceCore] RmlUi refused to remove context '{}'; it will be released by Rml::Shutdown().",
            Contexts.back()->GetName());
        Contexts.back()->InvalidateDocuments();
        Contexts.back()->Context = nullptr;
        Contexts.pop_back();
    }

    // Keep interfaces alive until RmlUi has released its global objects.
    Rml::Shutdown();
    Rml::SetRenderInterface(nullptr);
    Rml::SetFileInterface(nullptr);
    Rml::SetSystemInterface(nullptr);

    Renderer.Shutdown();
    if (GActiveManager == this)
        GActiveManager = nullptr;

    ResourceProvider = nullptr;
    Device = nullptr;
    bInitialized = false;
}

bool FUIManagerImpl::DestroyContextUnlocked(FUIContextImpl& Context)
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

bool FUIManagerImpl::DestroyContext(IUIContext& Context)
{
    std::lock_guard<std::recursive_mutex> Lock(Mutex);
    FUIContextImpl* Implementation = dynamic_cast<FUIContextImpl*>(&Context);
    return Implementation && DestroyContextUnlocked(*Implementation);
}

FUIManager::FUIManager()
    : Impl(new FUIManagerImpl())
{
}

FUIManager::~FUIManager()
{
    Shutdown();
}

bool FUIManager::Initialize(
    FRenderDevice& Device,
    IShaderProgramFactory& ShaderPrograms)
{
    return Impl && Impl->Initialize(Device, ShaderPrograms);
}

void FUIManager::Shutdown()
{
    if (Impl)
        Impl->Shutdown();
}

bool FUIManager::IsInitialized() const
{
    return Impl && Impl->IsInitialized();
}

IUIContext* FUIManager::CreateContext(const FUIContextDesc& Desc)
{
    return Impl ? Impl->CreateContext(Desc) : nullptr;
}

bool FUIManager::DestroyContext(IUIContext& Context)
{
    return Impl && Impl->DestroyContext(Context);
}

void FUIManager::SetResourceProvider(IUIResourceProvider* Provider)
{
    if (Impl)
        Impl->SetResourceProvider(Provider);
}

bool FUIManager::LoadFontFace(const FString& Path, bool bFallback)
{
    return Impl && Impl->LoadFontFace(Path, bFallback);
}
