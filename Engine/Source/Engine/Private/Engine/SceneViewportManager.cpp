#include "Engine/SceneViewportManager.h"

#include "Core.h"
#include "Async/ThreadContext.h"
#include "Engine/SceneViewport.h"
#include "Engine/SceneViewportRenderData.h"
#include "Application/SurfaceApplication.h"
#include "Input/SurfaceInputRouter.h"
#include "GameFramework/World.h"
#include "Render/SurfaceRenderTarget.h"
#include "Render/SurfaceTextureViewport.h"
#include "RenderCore/RenderDevice.h"
#include "Renderer/RendererSceneManager.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Viewport/SurfaceViewportManager.h"
#include "Window/SurfaceWindow.h"

FSceneViewportManager::FSceneViewportManager()
{
    for (TSharedPtr<FPreparedSceneFrame>& Buffer : PreparedFrameBuffers)
        Buffer = MakeShared<FPreparedSceneFrame>();
}

FSceneViewportManager::~FSceneViewportManager()
{
    DestroyAllViewports();
}

TSharedPtr<FSceneViewport> FSceneViewportManager::CreateViewport(
    SurfaceWindow& Window,
    const FSceneViewportDefinition& Definition,
    FRenderDevice& Device,
    IShaderProgramFactory& ShaderPrograms,
    RWorld* InWorld)
{
    auto RenderStateLock = FSurfaceApplication::Get().LockRenderState();
    FSurfaceRenderTarget* SurfaceTarget = Window.GetRenderTarget();
    FSurfaceViewportManager* SurfaceViewports = Window.GetViewportManager();
    if (!SurfaceTarget || !SurfaceTarget->IsValid() || !SurfaceViewports
        || !Device.IsInitialized())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport without a valid window surface and render device.");
        return TSharedPtr<FSceneViewport>();
    }

    const FIntPoint GameResolution = Window.GetGameResolution();
    const uint32_t Width = static_cast<uint32_t>(GameResolution.X);
    const uint32_t Height = static_cast<uint32_t>(GameResolution.Y);
    TSharedRef<FSceneViewport> Viewport = MakeSharedRef<FSceneViewport>();
    if (!Viewport->Create(Device, Width, Height, Definition))
        return TSharedPtr<FSceneViewport>();

    FSurfaceViewportDefinition SurfaceDefinition;
    SurfaceDefinition.DebugName = Definition.DebugName;
    SurfaceDefinition.Rect = Viewport->GetRect();
    SurfaceDefinition.ClearColor = Definition.ClearColor;
    // The scene texture is rendered at game resolution and composed across the
    // physical drawable. Surface coordinates and the swapchain stay physical.
    SurfaceDefinition.bFillSurface = Definition.bFillSurface;
    SurfaceDefinition.SortOrder = 10;
    SurfaceDefinition.InputPriority = Definition.InputPriority;
    SurfaceDefinition.InputPolicy = Definition.InputPolicy;

    TUniquePtr<FSurfaceTextureViewport> SurfaceLayer = MakeUnique<FSurfaceTextureViewport>();
    FTexture* SceneTexture = Viewport->GetSceneTexture();
    if (!SceneTexture
        || !SurfaceLayer->Create(
            SurfaceTarget->GetResource(),
            *SceneTexture,
            Device,
            ShaderPrograms,
            SurfaceDefinition,
            Window.GetDefinition().UpscalingFilter))
    {
        Viewport->Destroy();
        return TSharedPtr<FSceneViewport>();
    }

    FSceneViewport* ViewportPtr = Viewport.Get();
    SurfaceLayer->OnInput.AddLambda(
        [ViewportPtr](const FApplicationEvent& Event, const FIntPoint& LocalPoint)
        {
            ViewportPtr->OnSurfaceInput(Event, LocalPoint);
        });
    SurfaceLayer->OnFocusChanged.AddLambda(
        [this, ViewportPtr](bool bFocused)
        {
            if (bFocused)
                SetFocusedViewport(ViewportPtr);
            else
                ViewportPtr->SetFocused(false);
        });

    Viewport->SetWorld(InWorld);
    SurfaceViewports->AddViewport(*SurfaceLayer.Get());

    Entries.Emplace(FViewportEntry{
        Viewport,
        eastl::move(SurfaceLayer),
        &Window
    });
    Viewports.Add(Viewport);

    if (!Window.GetWindowHandler())
        Window.SetWindowHandler(this);

    TELOS_LOG(LogCore, Info,
        "[Engine] Created offscreen scene viewport {}x{} for window '{}'.",
        Viewport->GetRect().Width(),
        Viewport->GetRect().Height(),
        Window.GetTitle().CStr());

    return Viewport;
}

TSharedPtr<FSceneViewport> FSceneViewportManager::CreateOffscreenViewport(
    const FSceneViewportDefinition& Definition,
    uint32_t TargetWidth,
    uint32_t TargetHeight,
    FRenderDevice& Device,
    RWorld* InWorld)
{
    FThreadContext::CheckGameThread("FSceneViewportManager::CreateOffscreenViewport");
    auto RenderStateLock = FSurfaceApplication::Get().LockRenderState();
    if (!Device.IsInitialized() || TargetWidth == 0 || TargetHeight == 0)
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create an offscreen scene viewport without a live render device and non-zero dimensions.");
        return TSharedPtr<FSceneViewport>();
    }

    TSharedRef<FSceneViewport> Viewport = MakeSharedRef<FSceneViewport>();
    if (!Viewport->Create(Device, TargetWidth, TargetHeight, Definition))
        return TSharedPtr<FSceneViewport>();

    Viewport->SetWorld(InWorld);
    Viewport->SetRenderEnabled(false);

    TUniquePtr<FSurfaceTextureViewport> EmptySurfaceLayer;
    Entries.Emplace(FViewportEntry{
        Viewport,
        eastl::move(EmptySurfaceLayer),
        nullptr
    });
    Viewports.Add(Viewport);

    TELOS_LOG(LogCore, Info,
        "[Engine] Created standalone offscreen scene viewport {}x{}.",
        Viewport->GetRect().Width(),
        Viewport->GetRect().Height());
    return Viewport;
}

bool FSceneViewportManager::DestroyViewport(FSceneViewport& Viewport)
{
    auto RenderStateLock = FSurfaceApplication::Get().LockRenderState();
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FViewportEntry& Entry = Entries[Index];
        if (Entry.Viewport.Get() != &Viewport)
            continue;

        SurfaceWindow* Window = Entry.Window;
        FSurfaceInputRouter* InputRouter = Window ? Window->GetInputRouter() : nullptr;
        if (Window && Window->IsPointerCaptured() && InputRouter
            && Entry.SurfaceLayer.IsValid()
            && InputRouter->GetCapturedInputTarget() == Entry.SurfaceLayer.Get())
        {
            Window->SetPointerCapture(false);
        }
        if (Window && Window->GetViewportManager() && Entry.SurfaceLayer.IsValid())
            Window->GetViewportManager()->RemoveViewport(*Entry.SurfaceLayer.Get());
        Entry.SurfaceLayer.Reset();

        bool bHasOtherViewportsForWindow = false;
        for (int32_t OtherIndex = 0; OtherIndex < Entries.Num(); ++OtherIndex)
        {
            if (OtherIndex != Index && Entries[OtherIndex].Window == Window)
            {
                bHasOtherViewportsForWindow = true;
                break;
            }
        }
        if (Window && !bHasOtherViewportsForWindow && Window->GetWindowHandler() == this)
            Window->SetWindowHandler(nullptr);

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
    auto RenderStateLock = FSurfaceApplication::Get().LockRenderState();
    CurrentPreparedFrame.Reset();
    for (FViewportEntry& Entry : Entries)
    {
        FSurfaceInputRouter* InputRouter = Entry.Window
            ? Entry.Window->GetInputRouter() : nullptr;
        if (Entry.Window && Entry.Window->IsPointerCaptured() && InputRouter
            && Entry.SurfaceLayer.IsValid()
            && InputRouter->GetCapturedInputTarget() == Entry.SurfaceLayer.Get())
        {
            Entry.Window->SetPointerCapture(false);
        }
        if (Entry.Window && Entry.Window->GetViewportManager() && Entry.SurfaceLayer.IsValid())
            Entry.Window->GetViewportManager()->RemoveViewport(*Entry.SurfaceLayer.Get());
        Entry.SurfaceLayer.Reset();

        if (Entry.Window && Entry.Window->GetWindowHandler() == this)
            Entry.Window->SetWindowHandler(nullptr);

        Entry.Viewport->Destroy();
    }

    Entries.Empty();
    Viewports.Empty();
}

void FSceneViewportManager::PrepareRender(double TimeSeconds)
{
    FThreadContext::CheckGameThread("FSceneViewportManager::PrepareRender");

    // Drop an unsubmitted snapshot from an aborted previous Game Thread frame.
    CurrentPreparedFrame.Reset();
    for (uint32_t Offset = 0; Offset < 2; ++Offset)
    {
        const uint32_t Index = (NextPreparedFrameIndex + Offset) % 2;
        if (PreparedFrameBuffers[Index].GetSharedReferenceCount() != 1)
            continue;

        CurrentPreparedFrame = PreparedFrameBuffers[Index];
        NextPreparedFrameIndex = (Index + 1) % 2;
        break;
    }

    // REngine enforces at most one existing in-flight frame before preparing the
    // next one. If neither buffer is free, that frame-ownership invariant was broken.
    if (!CurrentPreparedFrame)
    {
        TELOS_LOG(LogCore, Fatal,
            "[Engine] No free scene viewport snapshot buffer; frame ownership is inconsistent.");
        return;
    }

    TArray<FPreparedSceneViewport>& Frame = CurrentPreparedFrame->Viewports;
    Frame.Empty();
    Frame.Reserve(Entries.Num());

    for (FViewportEntry& Entry : Entries)
    {
        FSceneViewportRenderData RenderData;
        Entry.Viewport->BuildRenderSnapshot(TimeSeconds, RenderData);
        Frame.Add(FPreparedSceneViewport(Entry.Viewport, RenderData));
    }
}

TSharedPtr<FPreparedSceneFrame> FSceneViewportManager::TakePreparedFrame()
{
    FThreadContext::CheckGameThread("FSceneViewportManager::TakePreparedFrame");
    TSharedPtr<FPreparedSceneFrame> Result = CurrentPreparedFrame;
    CurrentPreparedFrame.Reset();
    return Result;
}

void FSceneViewportManager::RenderPrepared(
    FRendererSceneManager& Scenes,
    IShaderProgramFactory* ShaderPrograms,
    const TSharedPtr<FPreparedSceneFrame>& PreparedFrame)
{
    FThreadContext::CheckRenderThread("FSceneViewportManager::RenderPrepared");
    if (!PreparedFrame.IsValid())
        return;

    for (const FPreparedSceneViewport& Prepared : PreparedFrame->Viewports)
    {
        Prepared.Viewport->RenderPreparedScene(
            Scenes, ShaderPrograms, Prepared.RenderData);
    }
}


void FSceneViewportManager::OnSurfaceResize(
    SurfaceWindow& Window,
    uint32_t Width,
    uint32_t Height)
{
    auto RenderStateLock = FSurfaceApplication::Get().LockRenderState();
    (void)Width;
    (void)Height;
    const FIntPoint GameResolution = Window.GetGameResolution();
    for (FViewportEntry& Entry : Entries)
        if (Entry.Window == &Window && Entry.Viewport.Get() != nullptr)
            Entry.Viewport->OnSurfaceResized(
                static_cast<uint32_t>(GameResolution.X),
                static_cast<uint32_t>(GameResolution.Y));
}

void FSceneViewportManager::OnSurfaceWindowDestroyed(SurfaceWindow& Window)
{
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
        if (Entries[Index].Window == &Window)
            DestroyViewport(*Entries[Index].Viewport.Get());
}



FSceneViewport* FSceneViewportManager::GetFocusedViewport() const
{
    for (const TSharedRef<FSceneViewport>& Viewport : Viewports)
        if (Viewport->IsFocused())
            return Viewport.Get();
    return nullptr;
}


void FSceneViewportManager::SetFocusedViewport(FSceneViewport* Viewport)
{
    for (const TSharedRef<FSceneViewport>& Existing : Viewports)
        Existing->SetFocused(Existing.Get() == Viewport);
}
