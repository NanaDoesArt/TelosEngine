#pragma once
#include "ApplicationAPI.h"
 #include "Application/ApplicationEvent.h"
#include "Application/InputTypes.h"
#include "Application/Window.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Templates/SmartPointer.h"
#include "HAL/Platform.h"
#include "Platform/PlatformApplication.h"

class FPlatformApplication;

class Application_API FApplication
{
public:
    static FApplication& Get();

    FApplication(const FApplication&) = delete;
    FApplication& operator=(const FApplication&) = delete;
    FApplication(FApplication&&) = delete;
    FApplication& operator=(FApplication&&) = delete;

    void SetHeadless(bool bHeadless);
    bool IsHeadless() const { return bHeadless; }

    void SetAutoExitOnWindowClose(bool bAutoExit) { bAutoExitOnWindowClose = bAutoExit; }
    bool GetAutoExitOnWindowClose() const { return bAutoExitOnWindowClose; }

    FWindow* CreateWindow(const FWindowDefinition& Definition = FWindowDefinition());
    void DestroyWindow(FWindow* Window);
    FWindow* FindWindow(FWindowId Id) const;
    const TArray<FWindow*>& GetWindows() const { return Windows; }

    void PumpEvents();
    void DrainEvents(TArray<FApplicationEvent>& Out);
    void InjectEvent(const FApplicationEvent& Event);

    FString GetClipboardText();
    void SetClipboardText(const FString& Text);
    void SetCursor(ECursorType Cursor);

    bool IsExitRequested() const { return bExitRequested; }
    void RequestExit() { bExitRequested = true; }
    bool IsInitialized() const;
    int32 GetWindowCount() const { return Windows.Num(); }

    void Shutdown();

private:
    FApplication();
    ~FApplication();

    bool EnsureInitialized();

    TUniquePtr<FPlatformApplication> PlatformApplication;
    TArray<FWindow*> Windows;
    TArray<FApplicationEvent> PendingEvents;
    bool bExitRequested = false;
    bool bHeadless = false;
    bool bAutoExitOnWindowClose = true;
};
