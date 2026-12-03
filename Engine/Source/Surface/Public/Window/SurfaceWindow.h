#pragma once

#include "SurfaceAPI.h"
#include "Application/Window.h"
#include "Math/Math.h"
#include "Templates/SmartPointer.h"
#include "Widget/SurfaceCompoundWidget.h"

class FSurfaceApplication;

// Declarative properties for a top-level Surface window. These are deliberately independent
// of SDL and other platform backends.
struct FSurfaceWindowDefinition
{
    FString Title = "Surface Window";
    FVector2D ClientSize = FVector2D(1280.0f, 720.0f);

    bool bResizable = true;
    bool bSupportsMaximize = true;
    bool bSupportsMinimize = true;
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

        // The Surface application decides when to show the native window, after it has
        // registered the SurfaceWindow and attached the native handle.
        Result.bVisible = false;
        return Result;
    }

    void AttachNativeWindow(FWindow* InWindow) { NativeWindow = InWindow; }
    void DetachNativeWindow() { NativeWindow = nullptr; }

    FSurfaceWindowDefinition Definition;
    FWindow* NativeWindow = nullptr; // FApplication owns the native FWindow.
};

// Fluent construction. Build() creates the widget-tree root, but does not create an OS window;
// AddWindow() performs that attachment once the Surface application is initialized.
template <typename TSurface>
class TSurfaceBuilder
{
    static_assert(std::is_same_v<TSurface, SurfaceWindow>,
        "The current Surface builder supports SurfaceWindow; other widget types can be added as their construction contracts are defined.");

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

    TSurfaceBuilder& SupportsMaximize(bool bEnabled)
    {
        Definition.bSupportsMaximize = bEnabled;
        return *this;
    }

    TSurfaceBuilder& SupportsMinimize(bool bEnabled)
    {
        Definition.bSupportsMinimize = bEnabled;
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
        return MakeSharedRef<TSurface>(Definition);
    }

private:
    FSurfaceWindowDefinition Definition;
};

template <typename TSurface>
TSurfaceBuilder<TSurface> NewSurface()
{
    return TSurfaceBuilder<TSurface>();
}
