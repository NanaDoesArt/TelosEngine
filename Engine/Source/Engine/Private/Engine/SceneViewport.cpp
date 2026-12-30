#include "Engine/SceneViewport.h"
#include "Engine/SceneViewportRenderData.h"

#include "Core.h"
#include "Async/ThreadContext.h"
#include "GameFramework/Camera.h"
#include "GameFramework/World.h"
#include "Object/Object.h"

#include <cmath>
#include <GameFramework/Components/CameraComponent.h>
#include "RenderCore/RenderTargetResource.h"
#include "RenderCore/RenderGraphResources.h"
#include "Renderer/SceneRenderer.h"
#include "Renderer/SceneViewFamily.h"
#include "Renderer/RendererSceneManager.h"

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
    // The scene pass only writes depth; shader sampling is reserved for shadow maps.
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

    RenderGraph = MakeUnique<FRDGBuilder>();
    SceneRenderer = MakeUnique<FSceneRenderer>();
    return true;
}

void FSceneViewport::Destroy()
{
    AdvanceStateGeneration();
    WorldId = 0;
    bRenderEnabled = true;
    SceneRenderer.Reset();
    if (RenderGraph.IsValid())
    {
        RenderGraph->ReleaseAll();
        RenderGraph->ClearPool();
        RenderGraph.Reset();
    }
    bFocused = false;
    SetRenderTargetResource(nullptr);
    OwnedTarget.Reset();
    Definition.Rect = FIntRect();
}

void FSceneViewport::ClearSceneTarget()
{
    if (!OwnedTarget || !OwnedTarget->IsValid())
        return;

    OwnedTarget->SetClearColor(Definition.ClearColor);
    OwnedTarget->Clear();
}

void FSceneViewport::SetRenderEnabled(bool bEnabled)
{
    FThreadContext::CheckGameThread("FSceneViewport::SetRenderEnabled");
    bRenderEnabled = bEnabled;
}

void FSceneViewport::SetWorld(RWorld* InWorld)
{
    FThreadContext::CheckGameThread("FSceneViewport::SetWorld");
    WorldId = InWorld ? InWorld->GetUniqueID() : 0;
}

RWorld* FSceneViewport::GetWorld() const
{
    FThreadContext::CheckGameThread("FSceneViewport::GetWorld");
    return WorldId != 0
        ? Cast<RWorld>(FObjectRegistry::Get().FindInstance(WorldId))
        : nullptr;
}

bool FSceneViewport::BuildRenderSnapshot(
    double TimeSeconds,
    FSceneViewportRenderData& OutData) const
{
    FThreadContext::CheckGameThread(
        "bool FSceneViewport::BuildRenderSnapshot");

    OutData = FSceneViewportRenderData{};
    OutData.SceneId = WorldId;
    OutData.ViewportGeneration = StateGeneration;
    OutData.TimeSeconds = TimeSeconds;
    OutData.bRenderEnabled = bRenderEnabled;

    if (!bRenderEnabled || !IsViewportValid())
        return false;

    RWorld* World = GetWorld();
    if (!World)
        return false;

    FRenderTargetResource* Resource = OwnedTarget.Get();
    WCamera* Camera = World->GetActiveCamera();
    WCameraComponent* CameraComponent = Camera ? nullptr : World->GetActiveCameraComponent();
    if (!Resource || (!Camera && !CameraComponent))
        return false;

    const FIntRect& Rect = GetRect();
    const float Width = static_cast<float>(Rect.Width());
    const float Height = static_cast<float>(Rect.Height());
    if (Width <= 0.0f || Height <= 0.0f)
        return false;

    const float FieldOfView = Camera ? Camera->GetFieldOfView() : CameraComponent->GetFieldOfView();
    const float NearClip = Camera ? Camera->GetNearClipPlane() : CameraComponent->GetNearClipPlane();
    const float FarClip = Camera ? Camera->GetFarClipPlane() : CameraComponent->GetFarClipPlane();
    if (!(FieldOfView > 0.0f && FieldOfView < 180.0f
        && NearClip > 0.0f && FarClip > NearClip))
    {
        return false;
    }

    constexpr float DegreesToRadians = 0.01745329251994329577f;
    const FRotator3f Rotation = Camera ? Camera->GetWorldRotation() : CameraComponent->GetWorldRotation();
    const FVector3f Forward = FVector3f::RotateVector(
        FVector3f(1.0f, 0.0f, 0.0f), Rotation).GetSafeNormal();
    const FVector3f Right = FVector3f::RotateVector(
        FVector3f(0.0f, 1.0f, 0.0f), Rotation).GetSafeNormal();
    const FVector3f Up = FVector3f::RotateVector(
        FVector3f(0.0f, 0.0f, 1.0f), Rotation).GetSafeNormal();
    const FVector3f Origin = Camera ? Camera->GetWorldLocation() : CameraComponent->GetWorldLocation();

    FSceneView View;
    View.ViewRect = Rect;
    View.BackgroundColor = Definition.ClearColor;
    View.ViewPosition = Origin;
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

    OutData.View = View;
    OutData.bHasView = true;
    return true;
}

void FSceneViewport::RenderPreparedScene(
    FRendererSceneManager& Scenes,
    IShaderProgramFactory* ShaderPrograms,
    const FSceneViewportRenderData& RenderData)
{
    FThreadContext::CheckRenderThread("FSceneViewport::RenderPreparedScene");

    if (!RenderData.bRenderEnabled || !IsViewportValid())
        return;

    // A queued snapshot may outlive a target resize. Never apply an old view rect
    // or projection to the replacement attachments; clear once and use next frame's
    // freshly captured camera data.
    if (RenderData.ViewportGeneration != StateGeneration)
    {
        ClearSceneTarget();
        return;
    }

    if (!RenderData.bHasView)
    {
        ClearSceneTarget();
        return;
    }

    // No World or gameplay pointer is read here. Resolve scene state solely through
    // the Renderer-owned scene manager on the Render Thread.
    FScene* Scene = Scenes.FindScene(RenderData.SceneId);
    FRenderTargetResource* Resource = OwnedTarget.Get();
    if (!Scene || !Resource || !RenderGraph.IsValid())
    {
        ClearSceneTarget();
        return;
    }

    FSceneViewFamily ViewFamily(*Scene, *Resource);
    ViewFamily.AddView(RenderData.View);

    FSceneRenderContext Context{
        *Resource,
        RenderData.View.ViewRect,
        RenderData.TimeSeconds,
        ShaderPrograms
    };

    // Rebuild graph-local handles and callbacks every frame while retaining the
    // builder's compatible transient pool and command/fence resources.
    RenderGraph->ReleaseAll();

    FRenderTargetResource* DirectionalShadowTarget = nullptr;
    FRDGTextureRef DirectionalShadowDepth = nullptr;
    if (!SceneRenderer->PrepareDirectionalShadowPass(
            Context, ViewFamily, DirectionalShadowTarget))
    {
        TELOS_LOG(LogCore, Warning,
            "[Engine] Failed to prepare the directional shadow depth target; scene rendering was skipped.");
        RenderGraph->ReleaseAll();
        ClearSceneTarget();
        return;
    }

    // A scene without a directional light has no shadow pass. Do not allocate
    // or clear a depth map in unlit scenes and benchmark fixtures.
    if (DirectionalShadowTarget)
    {
        DirectionalShadowDepth =
            RenderGraph->RegisterExternalDepthTexture(*DirectionalShadowTarget);
        if (!DirectionalShadowDepth)
        {
            TELOS_LOG(LogCore, Warning,
                "[Engine] Failed to import the directional shadow map into RDG; scene rendering was skipped.");
            RenderGraph->ReleaseAll();
            ClearSceneTarget();
            return;
        }

        FRDGPassDesc ShadowPass;
        ShadowPass.Name = FString("DirectionalShadowDepth");
        ShadowPass.Type = ERDGPassType::Graphics;
        FRDGTextureAccess& ShadowDepthOutput = ShadowPass.Textures.Emplace();
        ShadowDepthOutput.Texture = DirectionalShadowDepth;
        ShadowDepthOutput.Access = ERDGResourceAccess::Write;
        ShadowDepthOutput.State = ERHIResourceState::DepthWrite;
        ShadowPass.Execute.BindLambda(
            [this, &Context, &ViewFamily, DirectionalShadowDepth](FRDGPassContext& PassContext)
            {
                return SceneRenderer
                    && SceneRenderer->RenderDirectionalShadowPass(
                        Context, ViewFamily, PassContext, DirectionalShadowDepth);
            });
        if (!RenderGraph->AddPass(ShadowPass))
        {
            TELOS_LOG(LogCore, Warning,
                "[Engine] Failed to add the directional shadow depth pass; scene rendering was skipped.");
            RenderGraph->ReleaseAll();
            ClearSceneTarget();
            return;
        }
    }

    FTexture* SceneColorTexture = Resource->GetColorTexture();
    FRDGTextureRef SceneColor = SceneColorTexture
        ? RenderGraph->RegisterExternalTexture(
            *SceneColorTexture, ERHIResourceState::ShaderResource, Resource, 0)
        : nullptr;
    FTexture* SceneDepthTexture = Resource->GetDepthTexture();
    FRDGTextureRef SceneDepth = SceneDepthTexture
        ? RenderGraph->RegisterExternalDepthTexture(*Resource) : nullptr;
    if (!SceneColor || (SceneDepthTexture && !SceneDepth))
    {
        TELOS_LOG(LogCore, Warning,
            "[Engine] Failed to import scene color or available depth attachment into RDG.");
        RenderGraph->ReleaseAll();
        ClearSceneTarget();
        return;
    }

    FRDGPassDesc ScenePass;
    ScenePass.Name = Definition.DebugName;
    ScenePass.Type = ERDGPassType::Graphics;
    FRDGTextureAccess& SceneColorOutput = ScenePass.Textures.Emplace();
    SceneColorOutput.Texture = SceneColor;
    SceneColorOutput.Access = ERDGResourceAccess::Write;
    SceneColorOutput.State = ERHIResourceState::ShaderResource;
    if (SceneDepth)
    {
        FRDGTextureAccess& SceneDepthOutput = ScenePass.Textures.Emplace();
        SceneDepthOutput.Texture = SceneDepth;
        SceneDepthOutput.Access = ERDGResourceAccess::Write;
        SceneDepthOutput.State = ERHIResourceState::DepthWrite;
    }
    if (DirectionalShadowDepth)
    {
        FRDGTextureAccess& ShadowDepthInput = ScenePass.Textures.Emplace();
        ShadowDepthInput.Texture = DirectionalShadowDepth;
        ShadowDepthInput.Access = ERDGResourceAccess::Read;
        ShadowDepthInput.State = ERHIResourceState::DepthRead;
    }
    ScenePass.Execute.BindLambda(
        [this, &Context, &ViewFamily, SceneColor, DirectionalShadowDepth](FRDGPassContext& PassContext)
        {
            return SceneRenderer
                && SceneRenderer->RenderViewFamily(
                    Context, ViewFamily, PassContext, SceneColor, DirectionalShadowDepth);
        });

    const bool bAdded = RenderGraph->AddPass(ScenePass);
    const bool bExecuted = bAdded
        && RenderGraph->Execute(*Resource->GetRenderDevice());
    RenderGraph->ReleaseAll();

    if (!bExecuted)
    {
        TELOS_LOG(LogCore, Warning,
            "[Engine] Scene viewport render graph execution failed for '{}'.",
            Definition.DebugName.CStr());
        ClearSceneTarget();
    }
}

bool FSceneViewport::ResizeTarget(uint32_t Width, uint32_t Height)
{
    if (!OwnedTarget || Width == 0 || Height == 0)
        return false;

    if (OwnedTarget->GetWidth() == Width && OwnedTarget->GetHeight() == Height)
        return true;

    // The target's primary pass survives attachment recreation and is used by RDG.
    if (!OwnedTarget->Resize(Width, Height))
        return false;

    AdvanceStateGeneration();
    FViewport::Resize(Width, Height);
    return true;
}

void FSceneViewport::OnSurfaceResized(uint32_t Width, uint32_t Height)
{
    if (Width == 0 || Height == 0)
    {
        SetRect(FIntRect());
        AdvanceStateGeneration();
        return;
    }

    if (!ResizeTarget(Width, Height))
        return;

    if (Definition.bFillSurface)
        Definition.Rect = FIntRect(0, 0, static_cast<int32_t>(Width), static_cast<int32_t>(Height));
    else
        ClampRectToTarget();

    SetRect(Definition.Rect);
    AdvanceStateGeneration();
}

void FSceneViewport::AdvanceStateGeneration()
{
    ++StateGeneration;
    if (StateGeneration == 0)
        ++StateGeneration;
}

bool FSceneViewport::IsViewportValid() const
{
    return OwnedTarget.IsValid() && OwnedTarget->IsValid()
        && FViewport::IsValid() && !GetRect().IsEmpty();
}

FTexture* FSceneViewport::GetSceneTexture() const
{
    return OwnedTarget.IsValid() ? OwnedTarget->GetColorTexture() : nullptr;
}

bool FSceneViewport::OnSurfaceInput(
    const FApplicationEvent& Event,
    const FIntPoint& LocalPoint)
{
    // Surface selected this viewport as the recipient after its content layer
    // declined the event. Forward into the associated World here; World and gameplay
    // code never subscribe to the platform event stream independently.
    if (Event.Type == EApplicationEventType::MouseButtonDown)
        TELOS_LOG(LogCore, Info,
            "[SceneInputTrace] Viewport received click window={} local=({}, {}) world={}",
            Event.WindowId, LocalPoint.X, LocalPoint.Y, GetWorld() != nullptr);
    OnInput.Broadcast(Event, LocalPoint);
    if (RWorld* World = GetWorld())
        World->DispatchInputEvent(Event);
    return true;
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
