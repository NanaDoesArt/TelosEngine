#pragma once

#include "SurfaceAPI.h"
#include "Application/Window.h"
#include "Math/Math.h"
#include "Math/IntPoint.h"
#include "Content/SurfaceCoordinateSpace.h"
#include "Render/SurfaceRenderTarget.h"
#include "Render/SurfaceCompositor.h"
#include "Templates/SmartPointer.h"
#include "Viewport/SurfaceViewportManager.h"

class FSurfaceApplication;
class ISurfaceRenderer;
class FSurfaceWindowManager;
class FSurfaceInputRouter;
class FSurfaceContentLayer;
class FRenderDevice;
class FSurfaceRuntime;
class ISurfaceContext;
class ISurfaceWindowHandler;

struct FSurfaceWindowDefinition
{
    FString Title = "Surface Window";
    FVector2D ClientSize = FVector2D(1280.0f, 720.0f);
    FIntPoint GameResolution = FIntPoint(0, 0);
    // Surface content uses a separate coordinate space. Zero selects native drawable
    // resolution instead of inheriting a potentially low-resolution scene size.
    FIntPoint ContentResolution = FIntPoint(0, 0);
    bool bVSync = false;
    ERenderUpscalingFilter UpscalingFilter = ERenderUpscalingFilter::Bilinear;
    bool bResizable = true;
    bool bInitiallyVisible = true;
};

class Surface_API SurfaceWindow
{
public:
    explicit SurfaceWindow(const FSurfaceWindowDefinition& InDefinition = FSurfaceWindowDefinition());
    ~SurfaceWindow();

    const FString& GetTitle() const { return Definition.Title; }
    FVector2D GetClientSize() const
    {
        if (NativeWindow)
        {
            int32 Width = 0;
            int32 Height = 0;
            NativeWindow->GetSize(Width, Height);
            return FVector2D(static_cast<float>(Width), static_cast<float>(Height));
        }
        return Definition.ClientSize;
    }

    // Runtime window management. Calls that change native state must be made
    // on the Application/window-owning thread. OS requests can complete later;
    // the window getters and regular Application events report the applied state.
    void SetTitle(const FString& Title);
    bool SetClientSize(const FVector2D& Size);
    bool GetPosition(FIntPoint& OutPosition) const;
    FIntPoint GetPosition() const;
    bool SetPosition(const FIntPoint& Position);
    bool SetResizable(bool bResizable);
    bool Focus();
    bool Minimize();
    bool Maximize();
    bool Restore();
    bool IsFocused() const;
    bool IsMaximized() const;
    bool SetFullscreen(bool bFullscreen);
    bool IsFullscreen() const;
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
    FIntPoint GetContentResolution() const
    {
        if (Definition.ContentResolution.X > 0 && Definition.ContentResolution.Y > 0)
            return Definition.ContentResolution;
        if (LastFramebufferWidth > 0 && LastFramebufferHeight > 0)
            return FIntPoint(LastFramebufferWidth, LastFramebufferHeight);
        int32 Width = 0;
        int32 Height = 0;
        GetFramebufferSize(Width, Height);
        return FIntPoint(Width, Height);
    }
    const FSurfaceWindowDefinition& GetDefinition() const { return Definition; }
    FSurfaceCoordinateSpace GetGameCoordinateSpace() const;
    FSurfaceCoordinateSpace GetContentCoordinateSpace() const;

    bool IsAttached() const { return NativeWindow != nullptr; }
    bool IsMinimized() const { return bMinimized; }
    FWindowId GetWindowId() const { return NativeWindow ? NativeWindow->GetId() : InvalidWindowId; }
    FNativeWindowHandle GetNativeWindowHandle() const
    {
        return NativeWindow ? NativeWindow->GetNativeWindowHandle() : FNativeWindowHandle{};
    }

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

    FSurfaceRenderTarget* GetRenderTarget() const { return RenderTarget.Get(); }
    FSurfaceCompositor* GetCompositor() const { return Compositor.Get(); }
    FSurfaceViewportManager* GetViewportManager() const { return ViewportManager.Get(); }
    FSurfaceInputRouter* GetInputRouter() const { return InputRouter.Get(); }
    FRenderDevice* GetRenderDevice() const;
    ISurfaceContext* GetSurfaceContext() const;

    void SetWindowHandler(ISurfaceWindowHandler* InHandler) { WindowHandler = InHandler; }
    ISurfaceWindowHandler* GetWindowHandler() const { return WindowHandler; }

    bool IsVisible() const { return NativeWindow && NativeWindow->IsVisible(); }
    void Show() { if (NativeWindow) NativeWindow->Show(); }
    void Hide() { if (NativeWindow) NativeWindow->Hide(); }
    void RequestClose() { if (NativeWindow) NativeWindow->RequestClose(); }

    // Native pointer capture is controlled exclusively through the Surface window.
    bool SetPointerCapture(bool bCapture);
    bool SetPointerCapture(ISurfaceInputTarget& Owner, bool bCapture);
    bool IsPointerCaptured() const;

private:
    friend class FSurfaceApplication;
    friend class FSurfaceWindowManager;
    friend class FSurfaceApplicationSystemProvider;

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

    bool CreateRenderObjects(FRenderDevice& Device, uint32_t Width, uint32_t Height, FSurfaceRuntime* Runtime, ISurfaceRenderer* Renderer);
    void DestroyRenderObjects();
    bool ResizeRenderObjects(uint32_t Width, uint32_t Height);
    bool ProcessSurfaceInput(const FApplicationEvent& Event);
    void UpdateContent();

    FSurfaceWindowDefinition Definition;
    FWindow* NativeWindow = nullptr;
    int32 LastFramebufferWidth = 0;
    int32 LastFramebufferHeight = 0;
    float ContentScale = 1.0f;
    bool bMinimized = false;

    TUniquePtr<FSurfaceRenderTarget> RenderTarget;
    TUniquePtr<FSurfaceCompositor> Compositor;
    TUniquePtr<FSurfaceViewportManager> ViewportManager;
    TUniquePtr<FSurfaceInputRouter> InputRouter;
    TUniquePtr<FSurfaceContentLayer> ContentLayer;
    ISurfaceWindowHandler* WindowHandler = nullptr;
};

template <typename TSurface, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID>
class TSurfaceBuilder
{
    static_assert(std::is_same_v<TSurface, SurfaceWindow>,
        "The current Surface builder supports SurfaceWindow; other window types can be added when their construction contracts are defined.");
public:
    TSurfaceBuilder& Title(const FString& InTitle) { Definition.Title = InTitle; return *this; }
    TSurfaceBuilder& ClientSize(const FVector2D& InSize) { Definition.ClientSize = InSize; return *this; }
    TSurfaceBuilder& GameResolution(const FIntPoint& InSize) { Definition.GameResolution = InSize; return *this; }
    TSurfaceBuilder& ContentResolution(const FIntPoint& InSize) { Definition.ContentResolution = InSize; return *this; }
    TSurfaceBuilder& VSync(bool bEnabled) { Definition.bVSync = bEnabled; return *this; }
    TSurfaceBuilder& UpscalingFilter(ERenderUpscalingFilter Filter) { Definition.UpscalingFilter = Filter; return *this; }
    TSurfaceBuilder& Resizable(bool bEnabled) { Definition.bResizable = bEnabled; return *this; }
    TSurfaceBuilder& InitiallyVisible(bool bVisible) { Definition.bInitiallyVisible = bVisible; return *this; }
    TSharedRef<TSurface> Build() const { return MakeSharedRef<TSurface, ModuleId>(Definition); }
    operator TSharedRef<TSurface>() const { return Build(); }
private:
    FSurfaceWindowDefinition Definition;
};

template <typename TSurface, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID>
TSurfaceBuilder<TSurface, ModuleId> NewSurfaceBuilder()
{
    return TSurfaceBuilder<TSurface, ModuleId>();
}

#define NewSurface(Type) NewSurfaceBuilder<Type>()
