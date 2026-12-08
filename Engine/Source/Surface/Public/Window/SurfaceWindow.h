#pragma once

#include "SurfaceAPI.h"
#include "Application/Window.h"
#include "Math/Math.h"
#include "Templates/SmartPointer.h"
#include "Widget/SurfaceCompoundWidget.h"

class FSurfaceApplication;

struct FSurfaceWindowDefinition
{
    FString Title = "Surface Window";
    FVector2D ClientSize = FVector2D(1280.0f, 720.0f);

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

    const FString& GetTitle() const { return Definition.Title; }
    FVector2D GetClientSize() const { return Definition.ClientSize; }
    const FSurfaceWindowDefinition& GetDefinition() const { return Definition; }

    bool IsAttached() const { return NativeWindow != nullptr; }
    FWindowId GetWindowId() const { return NativeWindow ? NativeWindow->GetId() : InvalidWindowId; }
    FNativeWindowHandle GetNativeWindowHandle() const
    {
        return NativeWindow ? NativeWindow->GetNativeWindowHandle() : FNativeWindowHandle{};
    }

    bool IsVisible() const { return NativeWindow && NativeWindow->IsVisible(); }
    void Show() { if (NativeWindow) NativeWindow->Show(); }
    void Hide() { if (NativeWindow) NativeWindow->Hide(); }
    void RequestClose() { if (NativeWindow) NativeWindow->RequestClose(); }

private:
    friend class FSurfaceApplication;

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

    FSurfaceWindowDefinition Definition;
    FWindow* NativeWindow = nullptr; // FApplication owns the native FWindow.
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
