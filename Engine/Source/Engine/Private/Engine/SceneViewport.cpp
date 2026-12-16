#include "Engine/SceneViewport.h"

#include "Core.h"
#include "GameFramework/Camera.h"
#include "GameFramework/World.h"

#include <cmath>
#include <GameFramework/Components/CameraComponent.h>
#include <rtm/quatf.h>
#include "RenderCore/RenderTargetResource.h"
#include "Renderer/SceneRenderer.h"
#include "Renderer/SceneViewFamily.h"

FSceneViewport::FSceneViewport() = default;

FSceneViewport::~FSceneViewport()
{
    Destroy();
}

bool FSceneViewport::Create(FRenderTargetResource& InResource, const FSurfaceViewportDefinition& InDefinition)
{
    Destroy();

    if (!InResource.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport over an invalid render target.");
        return false;
    }

    SetRenderTargetResource(&InResource);
    if (!FViewport::IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[Engine] Cannot create a scene viewport without valid render-target state.");
        return false;
    }

    Definition = InDefinition;

    if (Definition.Rect.IsEmpty())
    {
        Definition.Rect = InResource.GetRect();
    }
    else
    {
        ClampRectToTarget();
    }
    SetRect(Definition.Rect);

    Pass = InResource.CreatePass(Definition.DebugName.CStr());
    if (!Pass.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[Engine] Failed to create the scene viewport render pass.");
        SetRenderTargetResource(nullptr);
        return false;
    }

    SceneRenderer = MakeUnique<FSceneRenderer>();
    return true;
}

void FSceneViewport::Destroy()
{
    SceneRenderer.Reset();
    Pass.Reset();
    bFocused = false;
    World = nullptr;
    SetRenderTargetResource(nullptr);
    Definition.Rect = FIntRect();
}

void FSceneViewport::Render(FRenderContext& Context)
{
    if (!IsViewportValid() || !World)
    {
        return;
    }

    FRenderTargetResource* Resource = GetRenderTargetResource();
    WCamera* Camera = World->GetActiveCamera();
    WCameraComponent* CameraComponent = Camera ? nullptr : World->GetActiveCameraComponent();
    if (!Resource || !Pass.IsValid() || (!Camera && !CameraComponent))
    {
        return;
    }

    const FIntRect& Rect = GetRect();
    const float Width = static_cast<float>(Rect.Width());
    const float Height = static_cast<float>(Rect.Height());
    if (Width <= 0.0f || Height <= 0.0f)
    {
        return;
    }

    const float FieldOfView = Camera ? Camera->GetFieldOfView() : CameraComponent->GetFieldOfView();
    const float NearClip = Camera ? Camera->GetNearClipPlane() : CameraComponent->GetNearClipPlane();
    const float FarClip = Camera ? Camera->GetFarClipPlane() : CameraComponent->GetFarClipPlane();
    if (!(FieldOfView > 0.0f && FieldOfView < 180.0f
        && NearClip > 0.0f && FarClip > NearClip))
    {
        return;
    }

    // Canonical engine coordinates are left-handed: +X forward, +Y right,
    // +Z up. WCameraComponent rotation uses Unreal-style pitch/yaw/roll in degrees.
    constexpr float DegreesToRadians = 0.01745329251994329577f;
    const FVector3f Euler = Camera ? Camera->GetWorldRotation() : CameraComponent->GetWorldRotation();
    const rtm::quatf Rotation = rtm::quat_normalize(
        rtm::quat_from_euler(
            Euler.X * DegreesToRadians,
            Euler.Y * DegreesToRadians,
            Euler.Z * DegreesToRadians));

    const FVector3f Forward = FVector3f::FromRTM(
        rtm::quat_mul_vector3(rtm::vector_set(1.0f, 0.0f, 0.0f, 0.0f), Rotation)).GetSafeNormal();
    const FVector3f Right = FVector3f::FromRTM(
        rtm::quat_mul_vector3(rtm::vector_set(0.0f, 1.0f, 0.0f, 0.0f), Rotation)).GetSafeNormal();
    const FVector3f Up = FVector3f::FromRTM(
        rtm::quat_mul_vector3(rtm::vector_set(0.0f, 0.0f, 1.0f, 0.0f), Rotation)).GetSafeNormal();
    const FVector3f Origin = Camera ? Camera->GetWorldLocation() : CameraComponent->GetWorldLocation();

    const auto Dot = [](const FVector3f& A, const FVector3f& B)
    {
        return FVector3f::DotProduct(A, B);
    };

    FSceneView View;
    View.ViewRect = Rect;
    View.BackgroundColor = Definition.ClearColor;

    // RTM uses row-vector multiplication. Each matrix axis below is one row;
    // translation therefore occupies the final row.
    View.ViewMatrix = rtm::matrix4x4f{
        rtm::vector_set(Right.X, Up.X, Forward.X, 0.0f),
        rtm::vector_set(Right.Y, Up.Y, Forward.Y, 0.0f),
        rtm::vector_set(Right.Z, Up.Z, Forward.Z, 0.0f),
        rtm::vector_set(-Dot(Origin, Right), -Dot(Origin, Up), -Dot(Origin, Forward), 1.0f)
    };

    const float AspectRatio = Width / Height;
    const float TanHalfFov = std::tan(FieldOfView * DegreesToRadians * 0.5f);
    const float YScale = 1.0f / TanHalfFov;
    const float XScale = YScale / AspectRatio;
    const float DepthScale = FarClip / (FarClip - NearClip);
    const float DepthOffset = -(NearClip * FarClip) / (FarClip - NearClip);

    // Left-handed perspective projection, forward +X, normalized depth [0, 1].
    View.ProjectionMatrix = rtm::matrix4x4f{
        rtm::vector_set(XScale, 0.0f, 0.0f, 0.0f),
        rtm::vector_set(0.0f, YScale, 0.0f, 0.0f),
        rtm::vector_set(0.0f, 0.0f, DepthScale, 1.0f),
        rtm::vector_set(0.0f, 0.0f, DepthOffset, 0.0f)
    };
    View.ViewProjectionMatrix = rtm::matrix_mul(View.ViewMatrix, View.ProjectionMatrix);

    FSceneViewFamily ViewFamily(World->GetScene(), *Resource, Context.DeltaSeconds);
    ViewFamily.AddView(View);

    FRenderContext ViewContext{
        *Resource,
        Rect,
        *Pass.Get(),
        Context.DeltaSeconds,
        Context.ShaderPrograms
    };

    if (SceneRenderer)
    {
        SceneRenderer->RenderViewFamily(ViewContext, ViewFamily);
    }
}

bool FSceneViewport::IsViewportValid() const
{
    return FViewport::IsValid() && Pass.IsValid() && !GetRect().IsEmpty();
}

void FSceneViewport::OnSurfaceResized(const FIntPoint& NewSurfaceSize)
{
    if (NewSurfaceSize.X <= 0 || NewSurfaceSize.Y <= 0)
    {
        Resize(0, 0);
        Definition.Rect = FIntRect();
        SetRect(Definition.Rect);
        return;
    }

    Resize(
        static_cast<uint32_t>(NewSurfaceSize.X),
        static_cast<uint32_t>(NewSurfaceSize.Y));

    if (Definition.bFillSurface)
    {
        Definition.Rect = FIntRect(0, 0, NewSurfaceSize.X, NewSurfaceSize.Y);
    }
    else
    {
        ClampRectToTarget();
    }

    SetRect(Definition.Rect);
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
    const FIntPoint Size = GetSizeXY();
    if (Size.X <= 0 || Size.Y <= 0)
    {
        Definition.Rect = FIntRect();
        return;
    }

    if (Definition.Rect.Min.X < 0)
    {
        Definition.Rect.Min.X = 0;
    }
    if (Definition.Rect.Min.Y < 0)
    {
        Definition.Rect.Min.Y = 0;
    }
    if (Definition.Rect.Max.X > Size.X)
    {
        Definition.Rect.Max.X = Size.X;
    }
    if (Definition.Rect.Max.Y > Size.Y)
    {
        Definition.Rect.Max.Y = Size.Y;
    }

    if (Definition.Rect.Min.X >= Definition.Rect.Max.X
        || Definition.Rect.Min.Y >= Definition.Rect.Max.Y)
    {
        Definition.Rect = FIntRect();
    }
}
