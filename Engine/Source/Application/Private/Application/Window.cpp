#include "Application/Window.h"
#include "Platform/PlatformApplication.h"
#include "Platform/PlatformWindow.h"

FWindow::FWindow(
    FPlatformApplication* InOwner,
    FPlatformWindow* InPlatformWindow,
    const FWindowDefinition& InDefinition)
    : Owner(InOwner)
    , PlatformWindow(InPlatformWindow)
    , Definition(InDefinition)
{
}

FWindow::~FWindow()
{
    if (Owner && PlatformWindow)
    {
        Owner->DestroyWindow(PlatformWindow);
    }

    PlatformWindow = nullptr;
}

FWindowId FWindow::GetId() const
{
    return PlatformWindow ? PlatformWindow->GetId() : InvalidWindowId;
}

FNativeWindowHandle FWindow::GetNativeWindowHandle() const
{
    return PlatformWindow
        ? PlatformWindow->GetNativeWindowHandle()
        : FNativeWindowHandle{};
}

void* FWindow::GetNativeHandle() const
{
    return PlatformWindow ? PlatformWindow->GetNativeHandle() : nullptr;
}

void FWindow::SetTitle(const FString& Title)
{
    if (!PlatformWindow)
    {
        return;
    }

    PlatformWindow->SetTitle(Title.CStr());
    Definition.Title = Title;
}

bool FWindow::SetSize(int32 Width, int32 Height)
{
    return PlatformWindow && Width > 0 && Height > 0
        && PlatformWindow->SetSize(Width, Height);
}

bool FWindow::GetPosition(int32& OutX, int32& OutY) const
{
    OutX = 0;
    OutY = 0;
    return PlatformWindow && PlatformWindow->GetPosition(OutX, OutY);
}

bool FWindow::SetPosition(int32 X, int32 Y)
{
    return PlatformWindow && PlatformWindow->SetPosition(X, Y);
}

bool FWindow::SetResizable(bool bResizable)
{
    return PlatformWindow && PlatformWindow->SetResizable(bResizable);
}

bool FWindow::Focus()
{
    return PlatformWindow && PlatformWindow->Focus();
}

bool FWindow::Minimize()
{
    return PlatformWindow && PlatformWindow->Minimize();
}

bool FWindow::Maximize()
{
    return PlatformWindow && PlatformWindow->Maximize();
}

bool FWindow::Restore()
{
    return PlatformWindow && PlatformWindow->Restore();
}

bool FWindow::IsFocused() const
{
    return PlatformWindow && PlatformWindow->IsFocused();
}

bool FWindow::IsMinimized() const
{
    return PlatformWindow && PlatformWindow->IsMinimized();
}

bool FWindow::IsMaximized() const
{
    return PlatformWindow && PlatformWindow->IsMaximized();
}

bool FWindow::SetFullscreen(bool bFullscreen)
{
    return PlatformWindow && PlatformWindow->SetFullscreen(bFullscreen);
}

bool FWindow::IsFullscreen() const
{
    return PlatformWindow && PlatformWindow->IsFullscreen();
}

void FWindow::GetSize(int32& OutWidth, int32& OutHeight) const
{
    OutWidth = 0;
    OutHeight = 0;

    if (PlatformWindow)
    {
        PlatformWindow->GetSize(OutWidth, OutHeight);
    }
}

void FWindow::GetFramebufferSize(int32& OutWidth, int32& OutHeight) const
{
    OutWidth = 0;
    OutHeight = 0;

    if (PlatformWindow)
    {
        PlatformWindow->GetFramebufferSize(OutWidth, OutHeight);
    }
}

float FWindow::GetPixelDensity() const
{
    return PlatformWindow ? PlatformWindow->GetPixelDensity() : 1.0f;
}

float FWindow::GetContentScale() const
{
    return PlatformWindow ? PlatformWindow->GetContentScale() : 1.0f;
}

void FWindow::Show()
{
    if (PlatformWindow)
    {
        PlatformWindow->Show();
    }
}

void FWindow::Hide()
{
    if (PlatformWindow)
    {
        PlatformWindow->Hide();
    }
}

bool FWindow::IsVisible() const
{
    return PlatformWindow && PlatformWindow->IsVisible();
}

bool FWindow::ShouldClose() const
{
    return PlatformWindow ? PlatformWindow->ShouldClose() : true;
}

void FWindow::RequestClose()
{
    if (PlatformWindow)
    {
        PlatformWindow->RequestClose();
    }
}

void FWindow::CancelCloseRequest()
{
    if (PlatformWindow)
    {
        PlatformWindow->CancelCloseRequest();
    }
}

bool FWindow::SetRelativeMouseMode(bool bEnabled)
{
    return PlatformWindow && PlatformWindow->SetRelativeMouseMode(bEnabled);
}

bool FWindow::IsRelativeMouseMode() const
{
    return PlatformWindow && PlatformWindow->IsRelativeMouseMode();
}

void FWindow::SetTextInputActive(bool bActive)
{
    if (PlatformWindow)
    {
        PlatformWindow->SetTextInputActive(bActive);
    }
}

bool FWindow::IsTextInputActive() const
{
    return PlatformWindow && PlatformWindow->IsTextInputActive();
}

void FWindow::SetTextInputArea(
    int32 X,
    int32 Y,
    int32 Width,
    int32 Height,
    int32 CursorOffset)
{
    if (PlatformWindow)
    {
        PlatformWindow->SetTextInputArea(
            X, Y, Width, Height, CursorOffset);
    }
}