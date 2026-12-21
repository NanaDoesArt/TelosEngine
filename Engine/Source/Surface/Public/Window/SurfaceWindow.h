#pragma once

#include "SurfaceAPI.h"
#include "Application/Window.h"
#include "Math/Math.h"
#include "Math/IntPoint.h"
#include "Render/SurfaceRenderTarget.h"
#include "Render/SurfaceCompositor.h"
#include "Templates/SmartPointer.h"
#include "Viewport/SurfaceViewportManager.h"
#include "Widget/SurfaceCompoundWidget.h"

class FSurfaceApplication;
class FSurfaceRenderer;
class FRenderDevice;
class ISurfaceInputHandler;

struct FSurfaceWindowDefinition
{
    FString Title = "Surface Window";
    FVector2D ClientSize = FVector2D(1280.0f, 720.0f);
    // Zero selects the drawable size. A non-zero value defines the game's
    // logical render resolution independently of native window dimensions.
    FIntPoint GameResolution = FIntPoint(0, 0);
    bool bVSync = false;
    ERenderUpscalingFilter UpscalingFilter = ERenderUpscalingFilter::Bilinear;

    // The current Application backend exposes resizability as its only portable window
    // capability hint. Maximize/minimize button policies are platform-specific and are not
    // represented here until the backend can implement them consistently.
    bool bResizable = true;
    bool bInitiallyVisible = true;
};

class Surface_API SurfaceWindow : public SurfaceCompoundWidget
{
public:
    explicit SurfaceWindow(const FSurfaceWindowDefinition& InDefinition = FSurfaceWindowDefinition())
        : Definition(InDefinition)
    {
    }

    ~SurfaceWindow() override;

    const FString& GetTitle() const { return Definition.Title; }
    FVector2D GetClientSize() const { return Definition.ClientSize; }
    FIntPoint GetGameResolution() const
    {
        if (Definition.GameResolution.X > 0 && Definition.GameResolution.Y > 0)
            return Definition.GameResolution;
        if (LastFramebufferWidth > 0 && LastFramebufferHeight > 0)
            return FIntPoint(LastFramebufferWidth, LastFramebufferHeight);

        int32 Width = 0;
        int32 Height = 0;
        GetFramebufferSize(Width, Height);
        return FIntPoint(Width, Height);
    }
    const FSurfaceWindowDefinition& GetDefinition() const { return Definition; }

    bool IsAttached() const { return NativeWindow != nullptr; }
    FWindowId GetWindowId() const { return NativeWindow ? NativeWindow->GetId() : InvalidWindowId; }
    FNativeWindowHandle GetNativeWindowHandle() const
    {
        return NativeWindow ? NativeWindow->GetNativeWindowHandle() : FNativeWindowHandle{};
    }

    // Drawable size in pixels: the coordinate space of the window render target.
    void GetFramebufferSize(int32& OutWidth, int32& OutHeight) const
    {
        if (NativeWindow)
        {
            NativeWindow->GetFramebufferSize(OutWidth, OutHeight);
            return;
        }

        OutWidth = static_cast<int32>(Definition.ClientSize.X);
        OutHeight = static_cast<int32>(Definition.ClientSize.Y);
    }

    // The render target Surface owns for this window. Engine wraps it in its
    // game-thread-facing FRenderTarget; Surface code uses it directly.
    FSurfaceRenderTarget* GetRenderTarget() const { return RenderTarget.Get(); }
    FSurfaceCompositor* GetCompositor() const { return Compositor.Get(); }
    FSurfaceViewportManager* GetViewportManager() const { return ViewportManager.Get(); }
    FRenderDevice* GetRenderDevice() const;

    void SetInputHandler(ISurfaceInputHandler* InHandler) { InputHandler = InHandler; }
    ISurfaceInputHandler* GetInputHandler() const { return InputHandler; }

    bool IsVisible() const { return NativeWindow && NativeWindow->IsVisible(); }
    void Show() { if (NativeWindow) NativeWindow->Show(); }
    void Hide() { if (NativeWindow) NativeWindow->Hide(); }
    void RequestClose() { if (NativeWindow) NativeWindow->RequestClose(); }

private:
    friend class FSurfaceApplication;
    friend class FSurfaceRenderer;

    FWindowDefinition MakeNativeDefinition() const
    {
        FWindowDefinition Result;
        Result.Title = Definition.Title;
        Result.Width = static_cast<int32>(Definition.ClientSize.X);
        Result.Height = static_cast<int32>(Definition.ClientSize.Y);
        Result.bResizable = Definition.bResizable;
        Result.bVisible = false;
        return Result;
    }

    void AttachNativeWindow(FWindow* InWindow) { NativeWindow = InWindow; }
    void DetachNativeWindow() { NativeWindow = nullptr; }

    bool CreateRenderObjects(FRenderDevice& Device, uint32_t Width, uint32_t Height);
    void DestroyRenderObjects();
    bool ResizeRenderObjects(uint32_t Width, uint32_t Height);

    FSurfaceWindowDefinition Definition;
    FWindow* NativeWindow = nullptr; // FApplication owns the native FWindow.
    int32 LastFramebufferWidth = 0;
    int32 LastFramebufferHeight = 0;

    TUniquePtr<FSurfaceRenderTarget> RenderTarget;
    TUniquePtr<FSurfaceCompositor> Compositor;
    TUniquePtr<FSurfaceViewportManager> ViewportManager;
    ISurfaceInputHandler* InputHandler = nullptr;
};

template <typename TSurface, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID>
class TSurfaceBuilder
{
    static_assert(std::is_same_v<TSurface, SurfaceWindow>,
        "The current Surface builder supports SurfaceWindow; other widget types can be added when their construction contracts are defined.");

public:
    TSurfaceBuilder& Title(const FString& InTitle)
    {
        Definition.Title = InTitle;
        return *this;
    }

    TSurfaceBuilder& ClientSize(const FVector2D& InSize)
    {
        Definition.ClientSize = InSize;
        return *this;
    }

    TSurfaceBuilder& GameResolution(const FIntPoint& InSize)
    {
        Definition.GameResolution = InSize;
        return *this;
    }

    TSurfaceBuilder& VSync(bool bEnabled)
    {
        Definition.bVSync = bEnabled;
        return *this;
    }

    TSurfaceBuilder& UpscalingFilter(ERenderUpscalingFilter Filter)
    {
        Definition.UpscalingFilter = Filter;
        return *this;
    }

    TSurfaceBuilder& Resizable(bool bEnabled)
    {
        Definition.bResizable = bEnabled;
        return *this;
    }

    TSurfaceBuilder& InitiallyVisible(bool bVisible)
    {
        Definition.bInitiallyVisible = bVisible;
        return *this;
    }

    TSharedRef<TSurface> Build() const
    {
        return MakeSharedRef<TSurface, ModuleId>(Definition);
    }

    // Allows the concise form:
    // TSharedRef<SurfaceWindow> Window = NewSurface(SurfaceWindow).Title(...);
    operator TSharedRef<TSurface>() const
    {
        return Build();
    }

private:
    FSurfaceWindowDefinition Definition;
};

template <typename TSurface, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID>
TSurfaceBuilder<TSurface, ModuleId> NewSurfaceBuilder()
{
    return TSurfaceBuilder<TSurface, ModuleId>();
}

// Type-token syntax is intentionally a macro because C++ cannot deduce a template
// argument from an untyped type name in a function argument:
// NewSurface(SurfaceWindow).Title(...);
#define NewSurface(Type) NewSurfaceBuilder<Type>()
