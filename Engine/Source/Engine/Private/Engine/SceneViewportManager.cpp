#include "Engine/SceneViewportManager.h"

#include "Core.h"
#include "Engine/SceneViewport.h"
#include "Engine/Engine.h"
#include "GameFramework/World.h"
#include "Render/SurfaceRenderTarget.h"
#include "Viewport/SurfaceViewportManager.h"
#include "Window/SurfaceWindow.h"

FSceneViewportManager::~FSceneViewportManager()
{
    DestroyAllViewports();
}

TSharedPtr<FSceneViewport> FSceneViewportManager::CreateViewport(
    SurfaceWindow& Window,
    const FSurfaceViewportDefinition& Definition,
    RWorld* InWorld)
{
    FSurfaceRenderTarget* SurfaceTarget = Window.GetRenderTarget();
    FSurfaceViewportManager* SurfaceViewports = Window.GetViewportManager();
    if (!SurfaceTarget || !SurfaceTarget->IsValid() || !SurfaceViewports)
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport for a window without render objects.");
        return TSharedPtr<FSceneViewport>();
    }

    TSharedRef<FSceneViewport> Viewport = MakeSharedRef<FSceneViewport>();
    if (!Viewport->Create(SurfaceTarget->GetResource(), Definition))
    {
        return TSharedPtr<FSceneViewport>();
    }

    FSceneViewport* ViewportPtr = Viewport.Get();
    const FDelegateHandle InputHandle = Viewport->OnInput.AddLambda(
        [this, ViewportPtr](const FApplicationEvent& Event, const FIntPoint& LocalPoint)
        {
            HandleViewportInput(*ViewportPtr, Event, LocalPoint);
        });
    Viewport->SetWorld(InWorld ? InWorld : (GEngine ? GEngine->GetWorld() : nullptr));

    Entries.Emplace(FViewportEntry{ Viewport, &Window, InputHandle });
    Viewports.Add(Viewport);
    SurfaceViewports->AddViewport(*Viewport.Get());

    if (!Window.GetInputHandler())
    {
        Window.SetInputHandler(this);
    }

    TELOS_LOG(LogCore, Info,
        "[Engine] Created scene viewport {}x{} on window '{}'.",
        Viewport->GetRect().Width(),
        Viewport->GetRect().Height(),
        Window.GetTitle().CStr());

    return Viewport;
}

bool FSceneViewportManager::DestroyViewport(FSceneViewport& Viewport)
{
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (Entries[Index].Viewport.Get() != &Viewport)
        {
            continue;
        }

        SurfaceWindow* Window = Entries[Index].Window;
        if (Window && Window->GetViewportManager())
        {
            Window->GetViewportManager()->RemoveViewport(Viewport);
        }
        if (Window && Window->GetInputHandler() == this && Entries.Num() == 1)
        {
            Window->SetInputHandler(nullptr);
        }

        // Detach the manager's subscription before releasing the viewport. The shared
        // viewport may remain alive after it is removed from this manager.
        Viewport.OnInput.Remove(Entries[Index].InputHandle);
        Viewport.Destroy();
        Entries.RemoveAt(Index);

        for (int32_t ViewportIndex = 0; ViewportIndex < Viewports.Num(); ++ViewportIndex)
        {
            if (Viewports[ViewportIndex].Get() == &Viewport)
            {
                Viewports.RemoveAt(ViewportIndex);
                break;
            }
        }

        return true;
    }

    return false;
}

void FSceneViewportManager::DestroyAllViewports()
{
    for (FViewportEntry& Entry : Entries)
    {
        if (Entry.Window && Entry.Window->GetViewportManager())
        {
            Entry.Window->GetViewportManager()->RemoveViewport(*Entry.Viewport.Get());
        }
        if (Entry.Window && Entry.Window->GetInputHandler() == this)
        {
            Entry.Window->SetInputHandler(nullptr);
        }

        // Remove the callback while both the event source and listener are alive.
        Entry.Viewport->OnInput.Remove(Entry.InputHandle);
        Entry.Viewport->Destroy();
    }

    Entries.Empty();
    Viewports.Empty();
}

bool FSceneViewportManager::OnSurfaceInput(
    const FApplicationEvent& Event,
    SurfaceWindow& Window)
{
    if (Event.Type == EApplicationEventType::WindowFocusChanged && !Event.bFocused)
    {
        ClearFocus();
        return false;
    }

    if (!Event.IsMouse() && !Event.IsKeyboard())
    {
        return false;
    }

    FSceneViewport* Viewport = nullptr;
    FIntPoint LocalPoint;
    bool bHasLocalPoint = false;

    if (Event.IsMouse())
    {
        Viewport = GetViewportUnderPoint(Window, Event.MouseX, Event.MouseY);
        if (Viewport)
        {
            int32 WindowWidth = 0;
            int32 WindowHeight = 0;
            Window.GetFramebufferSize(WindowWidth, WindowHeight);

            FVector2D ViewportPoint;
            if (WindowWidth > 0 && WindowHeight > 0
                && Viewport->MapWindowPoint(
                    Event.MouseX,
                    Event.MouseY,
                    static_cast<uint32_t>(WindowWidth),
                    static_cast<uint32_t>(WindowHeight),
                    ViewportPoint))
            {
                LocalPoint = FIntPoint(
                    static_cast<int32_t>(ViewportPoint.X),
                    static_cast<int32_t>(ViewportPoint.Y));
                bHasLocalPoint = true;
            }
        }
    }
    else
    {
        Viewport = GetFocusedViewport();
    }

    if (!Viewport)
    {
        ClearFocus();
        return false;
    }

    SetFocusedViewport(Viewport);
    return Viewport->OnSurfaceInput(Event, bHasLocalPoint ? LocalPoint : FIntPoint());
}

void FSceneViewportManager::OnSurfaceWindowDestroyed(SurfaceWindow& Window)
{
    // Iterating backwards keeps indexes valid while DestroyViewport removes entries.
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        if (Entries[Index].Window == &Window)
        {
            DestroyViewport(*Entries[Index].Viewport.Get());
        }
    }
}

void FSceneViewportManager::HandleViewportInput(
    FSceneViewport& Viewport,
    const FApplicationEvent& Event,
    const FIntPoint& LocalPoint)
{
    (void)LocalPoint;

    if (Event.Type == EApplicationEventType::WindowFocusChanged && !Event.bFocused)
    {
        Viewport.SetFocused(false);
        return;
    }

    SetFocusedViewport(&Viewport);
}

FSceneViewport* FSceneViewportManager::GetViewportUnderPoint(
    SurfaceWindow& Window,
    float WindowX,
    float WindowY) const
{
    int32 WindowWidth = 0;
    int32 WindowHeight = 0;
    Window.GetFramebufferSize(WindowWidth, WindowHeight);
    if (WindowWidth <= 0 || WindowHeight <= 0)
    {
        return nullptr;
    }

    // Later viewports sit above earlier ones, so hit-test from the top down.
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        const FViewportEntry& Entry = Entries[Index];
        if (Entry.Window != &Window)
        {
            continue;
        }

        FVector2D LocalPoint;
        if (Entry.Viewport->MapWindowPoint(
                WindowX,
                WindowY,
                static_cast<uint32_t>(WindowWidth),
                static_cast<uint32_t>(WindowHeight),
                LocalPoint))
        {
            return Entry.Viewport.Get();
        }
    }

    return nullptr;
}

FSceneViewport* FSceneViewportManager::GetFocusedViewport() const
{
    for (const TSharedRef<FSceneViewport>& Viewport : Viewports)
    {
        if (Viewport->IsFocused())
        {
            return Viewport.Get();
        }
    }

    return nullptr;
}

void FSceneViewportManager::ClearFocus()
{
    for (const TSharedRef<FSceneViewport>& Viewport : Viewports)
    {
        Viewport->SetFocused(false);
    }
}

void FSceneViewportManager::SetFocusedViewport(FSceneViewport* Viewport)
{
    for (const TSharedRef<FSceneViewport>& Existing : Viewports)
    {
        Existing->SetFocused(Existing.Get() == Viewport);
    }
}
