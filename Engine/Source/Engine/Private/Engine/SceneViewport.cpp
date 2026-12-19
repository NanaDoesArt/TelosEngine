#include "Engine/SceneViewport.h"

#include "Core.h"
#include "Async/ThreadContext.h"
#include "GameFramework/Camera.h"
#include "GameFramework/World.h"

#include <cmath>
#include <GameFramework/Components/CameraComponent.h>
#include "RenderCore/RenderTargetResource.h"
#include "Renderer/SceneRenderer.h"
#include "Renderer/SceneViewFamily.h"

FSceneViewport::FSceneViewport() = default;

FSceneViewport::~FSceneViewport()
{
    Destroy();
}

bool FSceneViewport::Create(
    FRenderDevice& Device,
    uint32_t TargetWidth,
    uint32_t TargetHeight,
    const FSceneViewportDefinition& InDefinition)
{
    Destroy();

    if (!Device.IsInitialized() || TargetWidth == 0 || TargetHeight == 0)
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport without a live render device and non-zero dimensions.");
        return false;
    }

    FRenderTargetResourceDesc TargetDesc;
    TargetDesc.Width = TargetWidth;
    TargetDesc.Height = TargetHeight;
    TargetDesc.ColorFormat = EPixelFormat::BGRA8;
    TargetDesc.DepthFormat = EPixelFormat::D24S8;
    TargetDesc.bWindow = false;

    OwnedTarget = MakeUnique<FRenderTargetResource>();
    if (!OwnedTarget->Create(Device, TargetDesc))
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the scene viewport's offscreen target.");
        OwnedTarget.Reset();
        return false;
    }

    SetRenderTargetResource(OwnedTarget.Get());
    if (!FViewport::IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport without valid offscreen render-target state.");
        SetRenderTargetResource(nullptr);
        OwnedTarget.Reset();
        return false;
    }

    Definition = InDefinition;
    if (Definition.Rect.IsEmpty())
        Definition.Rect = OwnedTarget->GetRect();
    else
        ClampRectToTarget();
    SetRect(Definition.Rect);

    Pass = OwnedTarget->CreatePass(Definition.DebugName.CStr());
    if (!Pass.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the scene viewport render pass.");
        SetRenderTargetResource(nullptr);
        OwnedTarget.Reset();
        return false;
    }

    SceneRenderer = MakeUnique<FSceneRenderer>();
    return true;
}

void FSceneViewport::Destroy()
{
    PreparedViewFamily.Reset();
    SceneRenderer.Reset();
    Pass.Reset();
    bFocused = false;
    World = nullptr;
    SetRenderTargetResource(nullptr);
    OwnedTarget.Reset();
    Definition.Rect = FIntRect();
}

void FSceneViewport::ClearSceneTarget()
{
    if (!OwnedTarget || !Pass.IsValid() || !OwnedTarget->IsValid())
        return;

    Pass->SetClearColor(Definition.ClearColor);
    Pass->Begin(*OwnedTarget, OwnedTarget->GetRect());
    Pass->End();
}

void FSceneViewport::PrepareRenderScene(float DeltaSeconds)
{
    FThreadContext::CheckGameThread("FSceneViewport::PrepareRenderScene");
    PreparedViewFamily.Reset();

    if (!IsViewportValid() || !World)
        return;

    FRenderTargetResource* Resource = OwnedTarget.Get();
    WCamera* Camera = World->GetActiveCamera();
    WCameraComponent* CameraComponent = Camera ? nullptr : World->GetActiveCameraComponent();
    if (!Resource || !Pass.IsValid() || (!Camera && !CameraComponent))
        return;

    const FIntRect& Rect = GetRect();
    const float Width = static_cast<float>(Rect.Width());
    const float Height = static_cast<float>(Rect.Height());
    if (Width <= 0.0f || Height <= 0.0f)
        return;

    const float FieldOfView = Camera ? Camera->GetFieldOfView() : CameraComponent->GetFieldOfView();
    const float NearClip = Camera ? Camera->GetNearClipPlane() : CameraComponent->GetNearClipPlane();
    const float FarClip = Camera ? Camera->GetFarClipPlane() : CameraComponent->GetFarClipPlane();
    if (!(FieldOfView > 0.0f && FieldOfView < 180.0f
        && NearClip > 0.0f && FarClip > NearClip))
    {
        return;
    }

    // Camera and World access stays on the Game Thread. Only the completed view
    // matrices and renderer-owned scene reference cross to the Render Thread.
    constexpr float DegreesToRadians = 0.01745329251994329577f;
    const FVector3f Euler = Camera ? Camera->GetWorldRotation() : CameraComponent->GetWorldRotation();
    const FVector3f Forward = FVector3f::RotateVector(
        FVector3f(1.0f, 0.0f, 0.0f), Euler).GetSafeNormal();
    const FVector3f Right = FVector3f::RotateVector(
        FVector3f(0.0f, 1.0f, 0.0f), Euler).GetSafeNormal();
    const FVector3f Up = FVector3f::RotateVector(
        FVector3f(0.0f, 0.0f, 1.0f), Euler).GetSafeNormal();
    const FVector3f Origin = Camera ? Camera->GetWorldLocation() : CameraComponent->GetWorldLocation();

    FSceneView View;
    View.ViewRect = Rect;
    View.BackgroundColor = Definition.ClearColor;
    View.ViewMatrix = FMatrix4x4f{{
        Right.X, Up.X, Forward.X, 0.0f,
        Right.Y, Up.Y, Forward.Y, 0.0f,
        Right.Z, Up.Z, Forward.Z, 0.0f,
        -FVector3f::DotProduct(Origin, Right),
        -FVector3f::DotProduct(Origin, Up),
        -FVector3f::DotProduct(Origin, Forward),
        1.0f
    }};

    const float AspectRatio = Width / Height;
    const float TanHalfFov = std::tan(FieldOfView * DegreesToRadians * 0.5f);
    const float YScale = 1.0f / TanHalfFov;
    const float XScale = YScale / AspectRatio;
    const float DepthScale = FarClip / (FarClip - NearClip);
    const float DepthOffset = -(NearClip * FarClip) / (FarClip - NearClip);

    View.ProjectionMatrix = FMatrix4x4f{{
        XScale, 0.0f, 0.0f, 0.0f,
        0.0f, YScale, 0.0f, 0.0f,
        0.0f, 0.0f, DepthScale, 1.0f,
        0.0f, 0.0f, DepthOffset, 0.0f
    }};
    View.ViewProjectionMatrix = View.ViewMatrix * View.ProjectionMatrix;

    PreparedViewFamily = MakeUnique<FSceneViewFamily>(World->GetScene(), *Resource, DeltaSeconds);
    PreparedViewFamily->AddView(View);
    if (!PreparedViewFamily->IsValid())
        PreparedViewFamily.Reset();
}

void FSceneViewport::RenderPreparedScene(IShaderProgramFactory* ShaderPrograms)
{
    FThreadContext::CheckRenderThread("FSceneViewport::RenderPreparedScene");

    if (!IsViewportValid())
    {
        PreparedViewFamily.Reset();
        return;
    }

    // A missing camera or invalid projection produces an intentionally cleared
    // scene target. No World or camera pointer is read on this thread.
    if (!PreparedViewFamily)
    {
        ClearSceneTarget();
        return;
    }

    FRenderTargetResource* Resource = OwnedTarget.Get();
    if (!Resource || !Pass.IsValid())
    {
        PreparedViewFamily.Reset();
        return;
    }

    const FIntRect Rect = PreparedViewFamily->Views[0].ViewRect;
    FSceneRenderContext Context{
        *Resource,
        Rect,
        *Pass.Get(),
        PreparedViewFamily->DeltaSeconds,
        ShaderPrograms
    };

    if (SceneRenderer)
        SceneRenderer->RenderViewFamily(Context, *PreparedViewFamily);

    PreparedViewFamily.Reset();
}

bool FSceneViewport::ResizeTarget(uint32_t Width, uint32_t Height)
{
    if (!OwnedTarget || Width == 0 || Height == 0)
        return false;

    if (OwnedTarget->GetWidth() == Width && OwnedTarget->GetHeight() == Height)
        return true;

    // Wait for the viewport's previous submission before replacing its attachments.
    Pass.Reset();
    if (!OwnedTarget->Resize(Width, Height))
        return false;

    Pass = OwnedTarget->CreatePass(Definition.DebugName.CStr());
    if (!Pass.IsValid())
        return false;

    FViewport::Resize(Width, Height);
    return true;
}

void FSceneViewport::OnSurfaceResized(uint32_t Width, uint32_t Height)
{
    if (Width == 0 || Height == 0)
    {
        SetRect(FIntRect());
        return;
    }

    if (!ResizeTarget(Width, Height))
        return;

    if (Definition.bFillSurface)
        Definition.Rect = FIntRect(0, 0, static_cast<int32_t>(Width), static_cast<int32_t>(Height));
    else
        ClampRectToTarget();

    SetRect(Definition.Rect);
}

bool FSceneViewport::IsViewportValid() const
{
    return OwnedTarget.IsValid() && FViewport::IsValid()
        && Pass.IsValid() && !GetRect().IsEmpty();
}

FTexture* FSceneViewport::GetSceneTexture() const
{
    return OwnedTarget.IsValid() ? OwnedTarget->GetColorTexture() : nullptr;
}

bool FSceneViewport::OnSurfaceInput(
    const FApplicationEvent& Event,
    const FIntPoint& LocalPoint)
{
    OnInput.Broadcast(Event, LocalPoint);
    return OnInput.IsBound() && (Event.IsMouse() || Event.IsKeyboard());
}

void FSceneViewport::ClampRectToTarget()
{
    if (!OwnedTarget)
    {
        Definition.Rect = FIntRect();
        return;
    }

    const FIntRect TargetRect = OwnedTarget->GetRect();
    if (Definition.Rect.Min.X < TargetRect.Min.X)
        Definition.Rect.Min.X = TargetRect.Min.X;
    if (Definition.Rect.Min.Y < TargetRect.Min.Y)
        Definition.Rect.Min.Y = TargetRect.Min.Y;
    if (Definition.Rect.Max.X > TargetRect.Max.X)
        Definition.Rect.Max.X = TargetRect.Max.X;
    if (Definition.Rect.Max.Y > TargetRect.Max.Y)
        Definition.Rect.Max.Y = TargetRect.Max.Y;

    if (Definition.Rect.Min.X >= Definition.Rect.Max.X
        || Definition.Rect.Min.Y >= Definition.Rect.Max.Y)
    {
        Definition.Rect = FIntRect();
    }
}
