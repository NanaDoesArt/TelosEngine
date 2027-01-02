#include "RenderTest/RenderTestEngine.h"
#include "RenderTestScene.h"
#include "RenderTestAssets.h"

#include "Core.h"
#include "Application/Application.h"
#include "Engine/Engine.h"
#include "Engine/SceneViewport.h"
#include "Engine/SceneViewportManager.h"
#include "Config/ConfigSystem.h"
#include "Misc/ContentStore.h"
#include "Misc/FileSystem.h"
#include "Misc/Paths.h"
#include "GameFramework/World.h"
#include "GameFramework/WorldObject.h"
#include "GameFramework/Components/StaticMeshComponent.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "RHI/RHIDevice.h"
#include "RHI/Primitives.h"
#include "Logging/Log.h"
#include "Math/Math.h"
#include "Application/SurfaceApplication.h"
#include "Window/SurfaceWindow.h"
#include "Window/SurfaceWindowHandler.h"
#include "Content/SurfaceContext.h"
#include "Content/SurfaceCoordinateSpace.h"
#include "Content/SurfaceDocument.h"
#include "Content/SurfaceElement.h"
#include "Content/SurfaceRuntime.h"
#include "Input/SurfaceInputRouter.h"
#include "Viewport/SurfaceViewport.h"
#include "Viewport/SurfaceViewportManager.h"
#include "Render/SurfaceCompositor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <chrono>
#include <memory>
#include <vector>

namespace
{
    class FSurfaceInputRouterTestTarget final : public ISurfaceInputTarget
    {
    public:
        bool IsInputTargetValid() const override { return true; }
        FIntRect GetInputRect() const override { return InputRect; }
        int32_t GetInputPriority() const override { return 0; }
        ESurfaceInputPolicy GetInputPolicy(
            const FApplicationEvent&, const FIntPoint&) const override
        {
            return ESurfaceInputPolicy::Handle;
        }
        bool OnSurfaceInput(const FApplicationEvent& Event, const FIntPoint& LocalPoint) override
        {
            LastEvent = Event;
            LastLocalPoint = LocalPoint;
            ++InputCount;
            return true;
        }
        void OnSurfaceFocusChanged(bool bFocused) override
        {
            if (FocusChanged)
                FocusChanged(bFocused);
        }
        void OnSurfaceHoverChanged(bool bHovered) override
        {
            if (bHovered)
                ++HoverGained;
            else
                ++HoverLost;
        }
        void OnSurfacePointerHoverChanged(
            const FApplicationEvent& Event, bool bHovered) override
        {
            LastPointerHoverEvent = Event;
            if (bHovered)
                ++PointerHoverGained;
            else
                ++PointerHoverLost;
        }

        FIntRect InputRect = FIntRect(0, 0, 100, 100);
        FApplicationEvent LastEvent;
        FIntPoint LastLocalPoint;
        FApplicationEvent LastPointerHoverEvent;
        int32_t InputCount = 0;
        int32_t HoverGained = 0;
        int32_t HoverLost = 0;
        int32_t PointerHoverGained = 0;
        int32_t PointerHoverLost = 0;
        std::function<void(bool)> FocusChanged;
    };

    class FSurfaceWindowLifecycleTestHandler final : public ISurfaceWindowHandler
    {
    public:
        void OnSurfaceWindowMoved(SurfaceWindow&, int32_t X, int32_t Y) override
        {
            bSawExpectedMove |= X == 123 && Y == 456;
            ++MoveCount;
        }

        void OnSurfaceWindowMaximized(SurfaceWindow&) override
        {
            ++MaximizeCount;
        }

        void OnSurfaceWindowFullscreenChanged(
            SurfaceWindow&, bool bFullscreen) override
        {
            bSawFullscreenEnter |= bFullscreen;
            bSawFullscreenExit |= !bFullscreen;
        }

        int32_t MoveCount = 0;
        int32_t MaximizeCount = 0;
        bool bSawExpectedMove = false;
        bool bSawFullscreenEnter = false;
        bool bSawFullscreenExit = false;
    };

    bool ValidateSurfaceWindowLifecycleNotifications(SurfaceWindow& Window)
    {
        FSurfaceWindowLifecycleTestHandler Handler;
        ISurfaceWindowHandler* PreviousHandler = Window.GetWindowHandler();
        Window.SetWindowHandler(&Handler);

        const FWindowId WindowId = Window.GetWindowId();
        FApplication::Get().InjectEvent(
            FApplicationEvent::MakeMoved(WindowId, 123, 456));
        FApplication::Get().InjectEvent(
            FApplicationEvent::MakeMaximized(WindowId));
        FApplication::Get().InjectEvent(
            FApplicationEvent::MakeFullscreenChanged(WindowId, true));
        FApplication::Get().InjectEvent(
            FApplicationEvent::MakeFullscreenChanged(WindowId, false));

        FSurfaceApplication::Get().Tick();
        Window.SetWindowHandler(PreviousHandler);

        return Handler.MoveCount >= 1
            && Handler.MaximizeCount >= 1
            && Handler.bSawExpectedMove
            && Handler.bSawFullscreenEnter
            && Handler.bSawFullscreenExit;
    }

    bool ValidateSurfaceCoordinateSpace()
    {
        FSurfaceCoordinateSpace CoordinateSpace;
        CoordinateSpace.PhysicalSize = FIntPoint(1920, 1080);
        CoordinateSpace.LogicalSize = FIntPoint(960, 540);
        CoordinateSpace.DensityScale = 1.5f;

        const FIntPoint LogicalPoint =
            CoordinateSpace.PhysicalToLogical(FIntPoint(1920, 1080));
        const FIntPoint PhysicalPoint =
            CoordinateSpace.LogicalToPhysical(FIntPoint(480, 270));
        const FVector2f LogicalSubpixel =
            CoordinateSpace.PhysicalToLogical(FVector2f(961.0f, 541.0f));
        const FIntRect PhysicalRect =
            CoordinateSpace.LogicalToPhysical(FIntRect(10, 20, 110, 220));

        if (!CoordinateSpace.IsValid()
            || LogicalPoint.X != 960 || LogicalPoint.Y != 540
            || PhysicalPoint.X != 960 || PhysicalPoint.Y != 540
            || std::abs(LogicalSubpixel.X - 480.5f) > 0.001f
            || std::abs(LogicalSubpixel.Y - 270.5f) > 0.001f
            || PhysicalRect.Min.X != 20 || PhysicalRect.Min.Y != 40
            || PhysicalRect.Max.X != 240 || PhysicalRect.Max.Y != 480
            || PhysicalRect.Width() != 220 || PhysicalRect.Height() != 440)
        {
            return false;
        }

        const FIntRect LogicalRect = CoordinateSpace.PhysicalToLogical(PhysicalRect);
        if (LogicalRect.Min != FIntPoint(10, 20)
            || LogicalRect.Max != FIntPoint(120, 240)
            || LogicalRect.Width() != 110 || LogicalRect.Height() != 220)
        {
            return false;
        }

        CoordinateSpace.DensityScale = 0.0f;
        return !CoordinateSpace.IsValid();
    }

    bool ValidateSurfacePointerRouting()
    {
        const auto Fail = [](const char* Stage)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Surface] Pointer-routing assertion failed: {}.", Stage);
            return false;
        };

        FSurfaceCoordinateSpace CoordinateSpace;
        CoordinateSpace.PhysicalSize = FIntPoint(300, 180);
        CoordinateSpace.LogicalSize = FIntPoint(450, 270);
        CoordinateSpace.DensityScale = 1.25f;
        if (!CoordinateSpace.IsValid())
            return Fail("coordinate-space setup");

        // Verify the public event helpers preserve the density measured by the
        // platform adapter. These are window-coordinate positions, not pixels.
        const FApplicationEvent MouseMove = FApplicationEvent::MakeMouseMove(
            7, 11.3f, 21.3f, 0.0f, 0.0f, 1.25f);
        const FApplicationEvent MouseButton = FApplicationEvent::MakeMouseButton(
            7, true, EMouseButton::Left, 11.3f, 21.3f, 2, 1.25f);
        const FApplicationEvent MouseWheel = FApplicationEvent::MakeMouseWheel(
            7, 0.0f, 1.0f, 11.3f, 21.3f, 1.25f);
        if (MouseMove.PixelDensity != 1.25f
            || MouseButton.PixelDensity != 1.25f || MouseButton.ClickCount != 2
            || MouseWheel.PixelDensity != 1.25f)
        {
            return Fail("event helper density metadata");
        }

        FSurfaceInputRouter Router;
        Router.SetCoordinateSpace(CoordinateSpace);
        FSurfaceInputRouterTestTarget Target;
        Router.AddInputTarget(Target);

        FApplicationEvent MouseEntered;
        MouseEntered.Type = EApplicationEventType::MouseEntered;
        MouseEntered.WindowId = 7;
        MouseEntered.MouseX = 10.9f;
        MouseEntered.MouseY = 20.9f;
        MouseEntered.PixelDensity = 1.25f;

        // Preserve subpixel framebuffer coordinates through the 1.5x logical
        // scale. Truncating to integer pixels first would hit x=19 instead of
        // x=20, which can disagree with the SurfaceCore/Rml pointer position.
        const FVector2f EnterPhysicalPoint(
            MouseEntered.MouseX * MouseEntered.PixelDensity,
            MouseEntered.MouseY * MouseEntered.PixelDensity);
        if (!Router.RouteSurfaceInput(MouseEntered, EnterPhysicalPoint)
            || Target.InputCount != 1
            || Target.LastEvent.Type != EApplicationEventType::MouseEntered
            || Target.LastLocalPoint != FIntPoint(20, 39)
            || Target.HoverGained != 1
            || Target.HoverLost != 0)
        {
            return Fail("mouse enter and physical-to-logical conversion");
        }

        const FVector2f MovePhysicalPoint(
            MouseMove.MouseX * MouseMove.PixelDensity,
            MouseMove.MouseY * MouseMove.PixelDensity);
        if (!Router.RouteSurfaceInput(MouseMove, MovePhysicalPoint)
            || Target.InputCount != 2
            || Target.LastEvent.Type != EApplicationEventType::MouseMove
            || Target.LastLocalPoint != FIntPoint(21, 39)
            || Target.HoverGained != 1
            || Target.HoverLost != 0)
        {
            return Fail("mouse move and physical-to-logical conversion");
        }

        FApplicationEvent MouseLeft;
        MouseLeft.Type = EApplicationEventType::MouseLeft;
        MouseLeft.WindowId = 7;
        if (!Router.RouteSurfaceInput(MouseLeft, FVector2f::ZeroVector)
            || Target.InputCount != 3
            || Target.LastEvent.Type != EApplicationEventType::MouseLeft
            || Target.HoverLost != 1)
        {
            return Fail("mouse leave and hover cleanup");
        }

        // A native capture still receives the leave event, but window focus
        // loss must revoke that capture and deliver the focus transition.
        if (!Router.RouteSurfaceInput(MouseEntered, EnterPhysicalPoint)
            || !Router.CapturePointer(Target)
            || Router.GetCapturedInputTarget() != &Target
            || !Router.RouteSurfaceInput(
                MouseLeft, FVector2f::ZeroVector, true)
            || Router.GetCapturedInputTarget() != &Target
            || Target.HoverGained != 2 || Target.HoverLost != 2)
        {
            return Fail("native pointer capture across leave");
        }

        FApplicationEvent FocusLost;
        FocusLost.Type = EApplicationEventType::WindowFocusChanged;
        FocusLost.WindowId = 7;
        FocusLost.bFocused = false;
        if (!Router.RouteSurfaceInput(FocusLost, FVector2f::ZeroVector, true)
            || Router.GetCapturedInputTarget() != nullptr
            || Target.LastEvent.Type != EApplicationEventType::WindowFocusChanged)
        {
            return Fail("window focus-loss cleanup");
        }

        // Two independent contacts may own different targets simultaneously.
        FSurfaceInputRouter MultiPointerRouter;
        MultiPointerRouter.SetCoordinateSpace(CoordinateSpace);
        FSurfaceInputRouterTestTarget TouchTarget;
        FSurfaceInputRouterTestTarget PenTarget;
        TouchTarget.InputRect = FIntRect(0, 0, 50, 50);
        PenTarget.InputRect = FIntRect(50, 50, 150, 150);
        MultiPointerRouter.AddInputTarget(TouchTarget);
        MultiPointerRouter.AddInputTarget(PenTarget);

        const FApplicationEvent TouchDown = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerButtonDown,
            EPointerDeviceType::Touch, 100, 1,
            10.0f, 10.0f, 0.0f, 0.0f, 0.7f, 0, true);
        const FApplicationEvent PenDown = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerButtonDown,
            EPointerDeviceType::Pen, 200, 0,
            60.0f, 60.0f, 0.0f, 0.0f, 0.45f, 0, true, false, 15.0f, -10.0f);
        if (!MultiPointerRouter.RouteSurfaceInput(TouchDown, FVector2f(10.0f, 10.0f))
            || !MultiPointerRouter.RouteSurfaceInput(PenDown, FVector2f(60.0f, 60.0f))
            || MultiPointerRouter.GetCapturedInputTarget(TouchDown) != &TouchTarget
            || MultiPointerRouter.GetCapturedInputTarget(PenDown) != &PenTarget
            || TouchTarget.LastEvent.PointerDeviceId != 100
            || PenTarget.LastEvent.PointerDevice != EPointerDeviceType::Pen
            || std::abs(PenTarget.LastEvent.PointerPressure - 0.45f) > 0.001f
            || PenTarget.LastEvent.PointerTiltX != 15.0f)
        {
            return Fail("simultaneous touch/pen capture and pen metadata");
        }

        const FApplicationEvent TouchMove = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerMove,
            EPointerDeviceType::Touch, 100, 1,
            70.0f, 70.0f, 60.0f, 60.0f, 0.7f, 0, true);
        const FApplicationEvent PenMove = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerMove,
            EPointerDeviceType::Pen, 200, 0,
            10.0f, 10.0f, -50.0f, -50.0f, 0.4f, 0, true);
        if (!MultiPointerRouter.RouteSurfaceInput(TouchMove, FVector2f(70.0f, 70.0f))
            || !MultiPointerRouter.RouteSurfaceInput(PenMove, FVector2f(10.0f, 10.0f))
            || TouchTarget.LastEvent.PointerDevice != EPointerDeviceType::Touch
            || PenTarget.LastEvent.PointerDevice != EPointerDeviceType::Pen)
        {
            return Fail("independent captured touch/pen movement");
        }

        const FApplicationEvent TouchUp = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerButtonUp,
            EPointerDeviceType::Touch, 100, 1,
            70.0f, 70.0f, 0.0f, 0.0f, 0.0f, 0, false);
        const FApplicationEvent PenCancel = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerCancel,
            EPointerDeviceType::Pen, 200, 0,
            10.0f, 10.0f);
        if (!MultiPointerRouter.RouteSurfaceInput(TouchUp, FVector2f(70.0f, 70.0f))
            || !MultiPointerRouter.RouteSurfaceInput(PenCancel, FVector2f(10.0f, 10.0f))
            || MultiPointerRouter.GetCapturedInputTarget(TouchDown) != nullptr
            || MultiPointerRouter.GetCapturedInputTarget(PenDown) != nullptr
            || TouchTarget.PointerHoverGained != 1
            || TouchTarget.PointerHoverLost != 1
            || PenTarget.PointerHoverGained != 1
            || PenTarget.PointerHoverLost != 1)
        {
            return Fail("touch release and pen cancellation cleanup");
        }

        // A hovering pen leaving every target must release that target's hover
        // state without requiring a separate platform proximity event.
        const FApplicationEvent PenHover = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerMove,
            EPointerDeviceType::Pen, 201, 0,
            60.0f, 60.0f);
        const FApplicationEvent PenOutside = FApplicationEvent::MakePointer(
            7, EApplicationEventType::PointerMove,
            EPointerDeviceType::Pen, 201, 0,
            200.0f, 100.0f);
        const bool bPenHoverRouted = MultiPointerRouter.RouteSurfaceInput(
            PenHover, FVector2f(60.0f, 60.0f));
        const bool bPenOutsideRouted = MultiPointerRouter.RouteSurfaceInput(
            PenOutside, FVector2f(200.0f, 100.0f));
        // The outside move is not owned by any input target, so routing returns
        // false. It must still clear the previous hover owner synchronously.
        if (!bPenHoverRouted
            || bPenOutsideRouted
            || PenTarget.PointerHoverGained != 2
            || PenTarget.PointerHoverLost != 2
            || PenTarget.LastPointerHoverEvent.Type != EApplicationEventType::PointerMove
            || PenTarget.LastPointerHoverEvent.PointerDeviceId != 201
            || PenTarget.LastPointerHoverEvent.PointerId != 0
            || PenTarget.LastPointerHoverEvent.PointerX != 200.0f
            || PenTarget.LastPointerHoverEvent.PointerY != 100.0f)
        {
            return Fail("pen hover cleanup after leaving all targets");
        }
        return true;
    }

    bool ValidateSurfaceCorePointerInteraction(
        ISurfaceContext& Context,
        ISurfaceDocument& Document)
    {
        ISurfaceElement* Target = Document.GetElementById(FString("interaction-target"));
        if (!Target || !Context.Update())
            return false;

        const FSurfaceElementLayout Layout = Target->GetLayout();
        if (!Layout.bHasLayout || !Layout.bVisible
            || Layout.BorderSize.X <= 32.0f || Layout.BorderSize.Y <= 32.0f)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Surface] The pointer interaction target has no usable layout.");
            return false;
        }

        const float CenterX = Layout.AbsolutePosition.X + Layout.BorderSize.X * 0.5f;
        const float CenterY = Layout.AbsolutePosition.Y + Layout.BorderSize.Y * 0.5f;
        const float OutsideX = Layout.AbsolutePosition.X + Layout.BorderSize.X + 8.0f;
        int32_t PointerDownCount = 0;
        int32_t PointerMoveCount = 0;
        int32_t PointerUpCount = 0;
        int32_t PointerCancelCount = 0;
        int32_t PointerEnterCount = 0;
        int32_t PointerLeaveCount = 0;
        int32_t ClickCount = 0;
        int32_t MouseEventCount = 0;
        bool bMetadataValid = true;
        bool bTouchPrimaryValid = false;
        bool bFirstConcurrentTouchPrimary = false;
        bool bSecondConcurrentTouchSecondary = false;
        bool bPenMetadataValid = false;
        bool bCapturedMoveDelivered = false;
        bool bCapturedReleaseDelivered = false;

        const auto RecordPointerEvent = [&](FSurfaceEvent& Event)
        {
            if (Event.Type == FString("mousemove")
                || Event.Type == FString("mousedown")
                || Event.Type == FString("mouseup")
                || Event.Type == FString("mouseover")
                || Event.Type == FString("mouseout")
                || Event.Type == FString("mouseenter")
                || Event.Type == FString("mouseleave"))
            {
                ++MouseEventCount;
                return;
            }

            if (!Event.bHasPointerData)
            {
                bMetadataValid = false;
                return;
            }

            if (Event.Type == FString("pointerdown"))
            {
                ++PointerDownCount;
                if (Event.Pointer.Type == ESurfacePointerType::Touch
                    && Event.Pointer.DeviceId == 410)
                {
                    bTouchPrimaryValid = Event.Pointer.bPrimary
                        && Event.Pointer.PointerId == 1
                        && std::abs(Event.Pointer.Pressure - 0.5f) < 0.001f;
                }
                if (Event.Pointer.Type == ESurfacePointerType::Touch
                    && Event.Pointer.DeviceId == 430
                    && Event.Pointer.PointerId == 1)
                {
                    bFirstConcurrentTouchPrimary = Event.Pointer.bPrimary;
                }
                if (Event.Pointer.Type == ESurfacePointerType::Touch
                    && Event.Pointer.DeviceId == 430
                    && Event.Pointer.PointerId == 2)
                {
                    bSecondConcurrentTouchSecondary = !Event.Pointer.bPrimary;
                }
                if (Event.Pointer.Type == ESurfacePointerType::Pen
                    && Event.Pointer.DeviceId == 420)
                {
                    bPenMetadataValid =
                        Event.Pointer.PointerId == 0
                        && std::abs(Event.Pointer.Pressure - 0.65f) < 0.001f
                        && std::abs(Event.Pointer.TiltX - 15.0f) < 0.001f
                        && std::abs(Event.Pointer.TiltY + 8.0f) < 0.001f
                        && std::abs(Event.Pointer.Rotation - 12.0f) < 0.001f
                        && Event.Pointer.bInContact;
                }
            }
            else if (Event.Type == FString("pointermove"))
            {
                ++PointerMoveCount;
                if (Event.Pointer.Type == ESurfacePointerType::Touch
                    && Event.Pointer.DeviceId == 430
                    && Event.Pointer.PointerId == 1
                    && std::abs(Event.Pointer.Position.X - OutsideX) < 0.001f
                    && Event.TargetElement == Target)
                {
                    bCapturedMoveDelivered = true;
                }
            }
            else if (Event.Type == FString("pointerup"))
            {
                ++PointerUpCount;
                if (Event.Pointer.Type == ESurfacePointerType::Touch
                    && Event.Pointer.DeviceId == 430
                    && Event.Pointer.PointerId == 1
                    && std::abs(Event.Pointer.Position.X - OutsideX) < 0.001f
                    && Event.TargetElement == Target)
                {
                    bCapturedReleaseDelivered = true;
                }
            }
            else if (Event.Type == FString("pointercancel"))
            {
                ++PointerCancelCount;
            }
            else if (Event.Type == FString("pointerenter"))
            {
                ++PointerEnterCount;
            }
            else if (Event.Type == FString("pointerleave"))
            {
                ++PointerLeaveCount;
            }
            else if (Event.Type == FString("click"))
            {
                ++ClickCount;
            }
        };

        const char* EventNames[] = {
            "pointerdown", "pointermove", "pointerup", "pointercancel",
            "pointerenter", "pointerleave", "click",
            "mousemove", "mousedown", "mouseup",
            "mouseover", "mouseout", "mouseenter", "mouseleave"
        };
        std::vector<FSurfaceEventSubscriptionId> Subscriptions;
        for (const char* EventName : EventNames)
        {
            const FSurfaceEventSubscriptionId Id = Target->AddEventListener(
                FString(EventName), RecordPointerEvent);
            if (Id == InvalidSurfaceEventSubscriptionId)
            {
                for (FSurfaceEventSubscriptionId Existing : Subscriptions)
                    Target->RemoveEventListener(Existing);
                return false;
            }
            Subscriptions.emplace_back(Id);
        }

        const auto SendPointer = [&Context](
            ESurfaceInputEventType Type,
            ESurfacePointerType PointerType,
            uint64_t DeviceId,
            uint64_t PointerId,
            float X,
            float Y,
            float Pressure,
            bool bInContact,
            uint32_t Button = 0,
            float TiltX = 0.0f,
            float TiltY = 0.0f,
            float Rotation = 0.0f)
        {
            FSurfaceInputEvent Event;
            Event.Type = Type;
            Event.PointerType = PointerType;
            Event.PointerDeviceId = DeviceId;
            Event.PointerId = PointerId;
            Event.PointerButton = Button;
            Event.X = X;
            Event.Y = Y;
            Event.Pressure = Pressure;
            Event.TiltX = TiltX;
            Event.TiltY = TiltY;
            Event.Rotation = Rotation;
            Event.bPointerInContact = bInContact;
            return Context.ProcessInputEvent(Event);
        };

        // A tap is a native Surface touch sequence: it produces pointer events
        // and one click, without sending a mouse move or mouse-button event.
        const bool bTouchSequence =
            SendPointer(ESurfaceInputEventType::PointerButtonDown,
                ESurfacePointerType::Touch, 410, 1, CenterX, CenterY, 0.5f, true)
            && SendPointer(ESurfaceInputEventType::PointerMove,
                ESurfacePointerType::Touch, 410, 1, CenterX + 2.0f, CenterY + 1.0f, 0.4f, true)
            && SendPointer(ESurfaceInputEventType::PointerButtonUp,
                ESurfacePointerType::Touch, 410, 1, CenterX + 2.0f, CenterY + 1.0f, 0.0f, false);

        // A pen can hover independently of contact and retains its own pressure,
        // tilt, rotation, device identity, and pointer identity.
        const bool bPenSequence =
            SendPointer(ESurfaceInputEventType::PointerMove,
                ESurfacePointerType::Pen, 420, 0, CenterX, CenterY, 0.25f, false,
                0, 10.0f, -4.0f, 6.0f)
            && SendPointer(ESurfaceInputEventType::PointerButtonDown,
                ESurfacePointerType::Pen, 420, 0, CenterX, CenterY, 0.65f, true,
                0, 15.0f, -8.0f, 12.0f)
            && SendPointer(ESurfaceInputEventType::PointerMove,
                ESurfacePointerType::Pen, 420, 0, CenterX + 1.0f, CenterY + 1.0f, 0.6f, true,
                0, 15.0f, -8.0f, 12.0f)
            && SendPointer(ESurfaceInputEventType::PointerButtonUp,
                ESurfacePointerType::Pen, 420, 0, CenterX, CenterY, 0.0f, false,
                0, 15.0f, -8.0f, 12.0f)
            && SendPointer(ESurfaceInputEventType::PointerLeave,
                ESurfacePointerType::Pen, 420, 0, CenterX, CenterY, 0.0f, false);

        // Two contacts share one device but retain independent capture and
        // primary-pointer state. Moving the first contact off-target must not
        // turn its eventual release into a click.
        const bool bConcurrentTouchSequence =
            SendPointer(ESurfaceInputEventType::PointerButtonDown,
                ESurfacePointerType::Touch, 430, 1, CenterX, CenterY, 0.55f, true)
            && SendPointer(ESurfaceInputEventType::PointerButtonDown,
                ESurfacePointerType::Touch, 430, 2, CenterX, CenterY, 0.6f, true)
            && SendPointer(ESurfaceInputEventType::PointerMove,
                ESurfacePointerType::Touch, 430, 1, OutsideX, CenterY, 0.5f, true)
            && SendPointer(ESurfaceInputEventType::PointerMove,
                ESurfacePointerType::Touch, 430, 2, CenterX + 1.0f, CenterY + 1.0f, 0.5f, true)
            && SendPointer(ESurfaceInputEventType::PointerButtonUp,
                ESurfacePointerType::Touch, 430, 1, OutsideX, CenterY, 0.0f, false)
            && SendPointer(ESurfaceInputEventType::PointerButtonUp,
                ESurfacePointerType::Touch, 430, 2, CenterX + 1.0f, CenterY + 1.0f, 0.0f, false);

        // Cancellation must release the active state but never generate click.
        const bool bPenCancellation =
            SendPointer(ESurfaceInputEventType::PointerButtonDown,
                ESurfacePointerType::Pen, 440, 7, CenterX, CenterY, 0.7f, true)
            && SendPointer(ESurfaceInputEventType::PointerCancel,
                ESurfacePointerType::Pen, 440, 7, CenterX, CenterY, 0.0f, false);

        // Exercise the backend's real scroll-container lookup and drag handling
        // with a temporary overlay. It is removed before the first rendered frame.
        ISurfaceElement* Panel = Document.GetElementById(FString("surface-panel"));
        ISurfaceElement* ScrollProbe = Document.CreateElement(FString("div"));
        ISurfaceElement* ScrollContent = Document.CreateElement(FString("img"));
        bool bTouchScroll = Panel && ScrollProbe && ScrollContent;
        bool bScrollStyleSetup = false;
        bool bScrollLayoutValid = false;
        bool bScrollListenersValid = false;
        FSurfaceElementLayout ScrollProbeLayout;
        FSurfaceElementLayout ScrollContentLayout;
        int32_t ScrollProbeDownEvents = 0;
        int32_t ScrollProbeMoveEvents = 0;
        int32_t ScrollProbeUpEvents = 0;
        int32_t ScrollProbeScrollEvents = 0;
        int32_t ScrollProbeChildTargets = 0;
        if (bTouchScroll)
        {
            bScrollStyleSetup =
                ScrollProbe->SetStyleProperty(FString("position"), FString("absolute"))
                && ScrollProbe->SetStyleProperty(FString("left"), FString("124px"))
                && ScrollProbe->SetStyleProperty(FString("top"), FString("48px"))
                && ScrollProbe->SetStyleProperty(FString("width"), FString("184px"))
                && ScrollProbe->SetStyleProperty(FString("height"), FString("72px"))
                && ScrollProbe->SetStyleProperty(FString("overflow"), FString("scroll"))
                && ScrollProbe->SetStyleProperty(FString("pointer-events"), FString("auto"))
                && ScrollProbe->SetStyleProperty(FString("background-color"), FString("#263d58"))
                && ScrollProbe->SetStyleProperty(FString("z-index"), FString("1000"))
                && ScrollContent->SetStyleProperty(FString("width"), FString("160px"))
                && ScrollContent->SetStyleProperty(FString("height"), FString("240px"))
                && Panel->AppendChild(*ScrollProbe);
            if (bScrollStyleSetup)
            {
                ScrollContent->SetAttribute(
                    FString("src"), FString("/Project/RenderTest/Textures/NeutralGray"));
                ScrollContent->SetAttribute(
                    FString("alt"), FString("Touch scroll test content"));
            }
            // Use an image element as replaced content so the scroll extent is
            // real without introducing an unstyled text node or font dependency.
            bTouchScroll = bScrollStyleSetup;
            if (bTouchScroll)
                bTouchScroll = ScrollProbe->AppendChild(*ScrollContent)
                    && Context.Update();
        }

        FSurfaceEventCallback RecordScrollProbeEvent = [&](FSurfaceEvent& Event)
        {
            if (Event.TargetElement == ScrollContent)
                ++ScrollProbeChildTargets;
            if (Event.Type == FString("pointerdown"))
                ++ScrollProbeDownEvents;
            else if (Event.Type == FString("pointermove"))
                ++ScrollProbeMoveEvents;
            else if (Event.Type == FString("pointerup"))
                ++ScrollProbeUpEvents;
            else if (Event.Type == FString("scroll"))
                ++ScrollProbeScrollEvents;
        };
        FSurfaceEventSubscriptionId ScrollDownSubscription = InvalidSurfaceEventSubscriptionId;
        FSurfaceEventSubscriptionId ScrollMoveSubscription = InvalidSurfaceEventSubscriptionId;
        FSurfaceEventSubscriptionId ScrollUpSubscription = InvalidSurfaceEventSubscriptionId;
        FSurfaceEventSubscriptionId ScrollEventSubscription = InvalidSurfaceEventSubscriptionId;

        if (bTouchScroll)
        {
            ScrollDownSubscription = ScrollProbe->AddEventListener(
                FString("pointerdown"), RecordScrollProbeEvent);
            ScrollMoveSubscription = ScrollProbe->AddEventListener(
                FString("pointermove"), RecordScrollProbeEvent);
            ScrollUpSubscription = ScrollProbe->AddEventListener(
                FString("pointerup"), RecordScrollProbeEvent);
            ScrollEventSubscription = ScrollProbe->AddEventListener(
                FString("scroll"), RecordScrollProbeEvent);
            bScrollListenersValid =
                ScrollDownSubscription != InvalidSurfaceEventSubscriptionId
                && ScrollMoveSubscription != InvalidSurfaceEventSubscriptionId
                && ScrollUpSubscription != InvalidSurfaceEventSubscriptionId
                && ScrollEventSubscription != InvalidSurfaceEventSubscriptionId;

            ScrollProbeLayout = ScrollProbe->GetLayout();
            ScrollContentLayout = ScrollContent->GetLayout();
            bScrollLayoutValid = ScrollProbeLayout.bHasLayout
                && ScrollProbeLayout.ClientSize.Y > 0.0f
                && ScrollProbeLayout.ScrollExtent.Y > ScrollProbeLayout.ClientSize.Y
                && ScrollContentLayout.bHasLayout;
            bTouchScroll = bScrollListenersValid && bScrollLayoutValid;
            if (bTouchScroll)
            {
                const float ScrollX =
                    ScrollProbeLayout.AbsolutePosition.X + ScrollProbeLayout.ClientSize.X * 0.5f;
                const float ScrollY =
                    ScrollProbeLayout.AbsolutePosition.Y + ScrollProbeLayout.ClientSize.Y * 0.5f;
                const bool bProbeContainsPoint =
                    ScrollProbe->IsPointInside(FVector2f(ScrollX, ScrollY));
                const bool bContentContainsPoint =
                    ScrollContent->IsPointInside(FVector2f(ScrollX, ScrollY));

                // Keep the calls independent so a failed down/move does not hide
                // which stage of the native pointer sequence was rejected.
                const bool bScrollDown = SendPointer(
                    ESurfaceInputEventType::PointerButtonDown,
                    ESurfacePointerType::Touch, 450, 5, ScrollX, ScrollY, 0.5f, true);
                const float ScrollAfterDown = ScrollProbe->GetLayout().ScrollPosition.Y;
                const bool bScrollMove = SendPointer(
                    ESurfaceInputEventType::PointerMove,
                    ESurfacePointerType::Touch, 450, 5, ScrollX, ScrollY - 24.0f, 0.5f, true);
                const float ScrollAfterMove = ScrollProbe->GetLayout().ScrollPosition.Y;
                const bool bScrollUp = SendPointer(
                    ESurfaceInputEventType::PointerButtonUp,
                    ESurfacePointerType::Touch, 450, 5, ScrollX, ScrollY - 24.0f, 0.0f, false);
                const bool bScrollUpdated = Context.Update();
                const FSurfaceElementLayout ScrollResult = ScrollProbe->GetLayout();
                bTouchScroll = bScrollDown && bScrollMove && bScrollUp && bScrollUpdated
                    && ScrollResult.ScrollPosition.Y > 0.0f;
                if (!bTouchScroll)
                {
                    TELOS_LOG(LogCore, Error,
                        "[RenderTest/Surface] Touch-scroll probe diagnostics "
                        "(inside-probe={}, inside-content={}, down={}, move={}, up={}, updated={}, "
                        "probe-events={}/{}/{}, child-targets={}, scroll-events={}, "
                        "scroll-top={}->{}->{}->{}, extent={}, client={}, point=({},{})).",
                        bProbeContainsPoint, bContentContainsPoint,
                        bScrollDown, bScrollMove, bScrollUp, bScrollUpdated,
                        ScrollProbeDownEvents, ScrollProbeMoveEvents, ScrollProbeUpEvents,
                        ScrollProbeChildTargets, ScrollProbeScrollEvents,
                        ScrollProbeLayout.ScrollPosition.Y, ScrollAfterDown, ScrollAfterMove,
                        ScrollResult.ScrollPosition.Y, ScrollResult.ScrollExtent.Y,
                        ScrollResult.ClientSize.Y, ScrollX, ScrollY);
                }
            }
        }

        if (!bScrollStyleSetup || !bScrollLayoutValid || !bScrollListenersValid)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Surface] Touch-scroll probe setup failed "
                "(elements={}, styles={}, listeners={}, probe-layout={}, content-layout={}, "
                "client={}, extent={}, content-size={}x{}).",
                Panel != nullptr && ScrollProbe != nullptr && ScrollContent != nullptr,
                bScrollStyleSetup, bScrollListenersValid,
                ScrollProbeLayout.bHasLayout, ScrollContentLayout.bHasLayout,
                ScrollProbeLayout.ClientSize.Y, ScrollProbeLayout.ScrollExtent.Y,
                ScrollContentLayout.BorderSize.X, ScrollContentLayout.BorderSize.Y);
        }

        if (ScrollProbe && ScrollProbe->IsValid())
        {
            if (ScrollDownSubscription != InvalidSurfaceEventSubscriptionId)
                ScrollProbe->RemoveEventListener(ScrollDownSubscription);
            if (ScrollMoveSubscription != InvalidSurfaceEventSubscriptionId)
                ScrollProbe->RemoveEventListener(ScrollMoveSubscription);
            if (ScrollUpSubscription != InvalidSurfaceEventSubscriptionId)
                ScrollProbe->RemoveEventListener(ScrollUpSubscription);
            if (ScrollEventSubscription != InvalidSurfaceEventSubscriptionId)
                ScrollProbe->RemoveEventListener(ScrollEventSubscription);
        }

        if (Panel && ScrollProbe && ScrollProbe->IsValid())
        {
            Panel->RemoveChild(*ScrollProbe);
            Context.Update();
        }

        for (FSurfaceEventSubscriptionId Id : Subscriptions)
            Target->RemoveEventListener(Id);

        const bool bValid = bTouchSequence && bPenSequence
            && bConcurrentTouchSequence && bPenCancellation && bTouchScroll
            && bMetadataValid && bTouchPrimaryValid
            && bFirstConcurrentTouchPrimary && bSecondConcurrentTouchSecondary
            && bPenMetadataValid
            && bCapturedMoveDelivered && bCapturedReleaseDelivered
            && PointerDownCount == 5
            && PointerMoveCount >= 5
            && PointerUpCount == 4
            && PointerCancelCount == 1
            && PointerEnterCount >= 4
            && PointerLeaveCount >= 4
            && ClickCount == 3
            && MouseEventCount == 0;
        if (!bValid)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Surface] Native pointer interaction failed "
                "(touch={}, pen={}, multi-touch={}, cancel={}, scroll={}, metadata={}, "
                "down={}, move={}, up={}, cancel-events={}, enter={}, leave={}, click={}, mouse-events={}, capture-move={}, capture-up={}).",
                bTouchSequence, bPenSequence, bConcurrentTouchSequence, bPenCancellation,
                bTouchScroll, bMetadataValid, PointerDownCount, PointerMoveCount, PointerUpCount,
                PointerCancelCount, PointerEnterCount, PointerLeaveCount, ClickCount,
                MouseEventCount, bCapturedMoveDelivered, bCapturedReleaseDelivered);
        }
        return bValid;
    }

    bool ValidateSurfaceInputRouterReentrancy()
    {
        FSurfaceInputRouter Router;
        FSurfaceInputRouterTestTarget First;
        FSurfaceInputRouterTestTarget Requested;
        FSurfaceInputRouterTestTarget Reentrant;
        int32_t FirstFocusGained = 0;
        int32_t FirstFocusLost = 0;
        int32_t RequestedFocusGained = 0;
        int32_t ReentrantFocusGained = 0;

        First.FocusChanged = [&](bool bFocused)
        {
            if (bFocused)
                ++FirstFocusGained;
            else
            {
                ++FirstFocusLost;
                Router.FocusInputTarget(Reentrant);
            }
        };
        Requested.FocusChanged = [&](bool bFocused)
        {
            if (bFocused)
                ++RequestedFocusGained;
        };
        Reentrant.FocusChanged = [&](bool bFocused)
        {
            if (bFocused)
                ++ReentrantFocusGained;
        };

        Router.AddInputTarget(First);
        Router.AddInputTarget(Requested);
        Router.AddInputTarget(Reentrant);

        if (!Router.FocusInputTarget(First))
            return false;

        // The first target redirects focus while handling its focus-loss
        // callback. The re-entrant choice must not be overwritten by the
        // original request after that callback returns.
        Router.FocusInputTarget(Requested);
        return Router.GetFocusedInputTarget() == &Reentrant
            && FirstFocusGained == 1
            && FirstFocusLost == 1
            && RequestedFocusGained == 0
            && ReentrantFocusGained == 1;
    }

    class FSurfaceViewportManagerTestViewport final : public ISurfaceViewport
    {
    public:
        const FSurfaceViewportDefinition& GetViewportDefinition() const override
        {
            return Definition;
        }
        FIntRect GetViewportRect() const override { return Definition.Rect; }
        bool IsViewportValid() const override { return true; }
        void OnSurfaceResized(const FSurfaceCoordinateSpace& InCoordinateSpace) override
        {
            LastCoordinateSpace = InCoordinateSpace;
            ++ResizeCount;
            if (OnResize)
                OnResize();
        }
        bool OnSurfaceInput(const FApplicationEvent&, const FIntPoint&) override
        {
            return false;
        }
        const char* GetLayerName() const override { return "ViewportManagerRegression"; }
        int32_t GetSortOrder() const override { return Definition.SortOrder; }
        void Render(FSurfaceRenderContext&) override {}
        bool AddToRenderGraph(
            FRDGBuilder&, FSurfaceRenderContext&, FRDGTextureRef, bool, bool) override
        {
            return true;
        }

        FSurfaceViewportDefinition Definition;
        FSurfaceCoordinateSpace LastCoordinateSpace;
        std::function<void()> OnResize;
        int32_t ResizeCount = 0;
    };

    bool ValidateSurfaceViewportManagerReentrancy()
    {
        {
            FSurfaceCompositor Compositor;
            FSurfaceInputRouter InputRouter;
            FSurfaceViewportManager Manager(Compositor, InputRouter);
            if (Manager.HasCoordinateSpace())
                return false;
            FSurfaceCoordinateSpace InitialCoordinateSpace;
            InitialCoordinateSpace.PhysicalSize = FIntPoint(1280, 960);
            InitialCoordinateSpace.LogicalSize = FIntPoint(640, 480);
            InitialCoordinateSpace.DensityScale = 1.5f;
            Manager.ResizeViewports(InitialCoordinateSpace);
            if (!Manager.HasCoordinateSpace()
                || Manager.GetCoordinateSpace().PhysicalSize.X != 1280
                || Manager.GetCoordinateSpace().DensityScale != 1.5f)
            {
                return false;
            }

            FSurfaceViewportManagerTestViewport Viewport;
            Viewport.OnResize = [&Manager, &Viewport]()
            {
                Manager.RemoveViewport(Viewport);
            };
            Manager.AddViewport(Viewport);

            // The initial resize callback removes the just-added viewport. It
            // must not be re-added to the other two registries after returning.
            if (Manager.ContainsViewport(&Viewport)
                || Compositor.GetNumLayers() != 0
                || InputRouter.FocusInputTarget(Viewport))
            {
                return false;
            }
        }

        {
            FSurfaceCompositor Compositor;
            FSurfaceInputRouter InputRouter;
            FSurfaceViewportManager Manager(Compositor, InputRouter);
            FSurfaceCoordinateSpace InitialCoordinateSpace;
            InitialCoordinateSpace.PhysicalSize = FIntPoint(1280, 960);
            InitialCoordinateSpace.LogicalSize = FIntPoint(640, 480);
            InitialCoordinateSpace.DensityScale = 1.5f;
            Manager.ResizeViewports(InitialCoordinateSpace);

            FSurfaceViewportManagerTestViewport First;
            FSurfaceViewportManagerTestViewport Second;
            Manager.AddViewport(First);
            Manager.AddViewport(Second);
            const int32_t SecondResizeCount = Second.ResizeCount;

            First.OnResize = [&Manager, &First]()
            {
                Manager.RemoveViewport(First);
            };
            FSurfaceCoordinateSpace ResizedCoordinateSpace;
            ResizedCoordinateSpace.PhysicalSize = FIntPoint(1600, 1200);
            ResizedCoordinateSpace.LogicalSize = FIntPoint(800, 600);
            ResizedCoordinateSpace.DensityScale = 2.0f;
            Manager.ResizeViewports(ResizedCoordinateSpace);

            // Removing the first entry must not cause the next live viewport
            // to be skipped by the resize iteration.
            if (Manager.ContainsViewport(&First)
                || !Manager.ContainsViewport(&Second)
                || Second.ResizeCount != SecondResizeCount + 1
                || Second.LastCoordinateSpace.PhysicalSize.X != 1600
                || Second.LastCoordinateSpace.DensityScale != 2.0f)
            {
                return false;
            }
        }

        return true;
    }

    struct FRenderTestVertex
    {
        float Position[3];
        float Normal[3];
        float UV0[2];
        float UV1[2];
        uint8_t Color[4];
    };
    
    struct FSingleMeshBenchmarkVertex
    {
        float Position[3];
        uint8_t Color[4];
    };

    // 4,000 x 2,500 quads produce exactly 20,000,000 triangles.
    // The 10,006,501 shared vertices require 32-bit indices.
    constexpr uint32_t SingleMeshBenchmarkCellsX = 4000;
    constexpr uint32_t SingleMeshBenchmarkCellsY = 2500;
    constexpr uint32_t SingleMeshBenchmarkVertexWidth =
        SingleMeshBenchmarkCellsX + 1;
    constexpr uint32_t SingleMeshBenchmarkVertexCount =
        SingleMeshBenchmarkVertexWidth * (SingleMeshBenchmarkCellsY + 1);
    constexpr uint32_t SingleMeshBenchmarkTriangleCount =
        SingleMeshBenchmarkCellsX * SingleMeshBenchmarkCellsY * 2;
    constexpr uint32_t SingleMeshBenchmarkIndexCount =
        SingleMeshBenchmarkTriangleCount * 3;
    static_assert(SingleMeshBenchmarkTriangleCount == 20'000'000);

    constexpr std::array<FRenderTestVertex, 3> MakeTestTriangleVertices()
    {
        // The triangle is authored in local XY with its apex along +X and its
        // base spanning local Y. Positive 90-degree pitch maps its apex to +Z.
        return {{
            {{-0.75f, -0.75f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, {255, 92, 126, 255}},
            {{-0.75f,  0.75f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}, {92, 255, 164, 255}},
            {{ 0.75f,  0.00f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {0.5f, 1.0f}, {104, 142, 255, 255}}
        }};
    }

    // The scene stress workload is intentionally adversarial: unique geometry ranges
    // alternate with repeated ranges so compatible instances are scattered throughout
    // the original scene order instead of arriving in contiguous batches.
    // Keep the visible benchmark small and responsive. Its interleaved ordering
    // still verifies that sorting gathers compatible variants into instance batches.
    constexpr uint32_t TestPrimitiveCount = 16384;
    constexpr uint32_t TestUniqueDrawCount = TestPrimitiveCount / 2;
    constexpr uint32_t TestInterleavedBatchVariantCount = 128;
    constexpr uint32_t TestInterleavedBatchPrimitiveCount = TestPrimitiveCount / 2;
    constexpr uint32_t TestInterleavedBatchInstancesPerVariant =
        TestInterleavedBatchPrimitiveCount / TestInterleavedBatchVariantCount;
    constexpr uint32_t TestIndexTriangleCount =
        TestUniqueDrawCount + TestInterleavedBatchVariantCount;
    constexpr uint32_t TestIndexCount = TestIndexTriangleCount * 3;
    static_assert(TestPrimitiveCount % 2 == 0);
    static_assert(TestInterleavedBatchPrimitiveCount % TestInterleavedBatchVariantCount == 0);
    constexpr uint32_t TestComputeGroupCount = 4096;
    constexpr uint32_t TestTargetWidth = 512;
    constexpr uint32_t TestTargetHeight = 512;

    std::array<uint16_t, TestIndexCount> MakeTestIndexBufferData()
    {
        std::array<uint16_t, TestIndexCount> Indices{};
        for (uint32_t TriangleIndex = 0; TriangleIndex < TestIndexTriangleCount; ++TriangleIndex)
        {
            const uint32_t FirstIndex = TriangleIndex * 3;
            Indices[FirstIndex + 0] = 0;
            Indices[FirstIndex + 1] = 1;
            Indices[FirstIndex + 2] = 2;
        }
        return Indices;
    }


    FTransform3f MakeStressWorldTransform(uint32_t Index)
    {
        constexpr uint32_t GridWidth = 128;
        constexpr float GridSpacing = 0.03f;
        constexpr float GridScale = 0.018f;

        const uint32_t Column = Index % GridWidth;
        const uint32_t Row = Index / GridWidth;

        FTransform3f Transform;
        // The reference triangle lies on X=5.0. Move the small grid slightly
        // farther from the camera (+X) so depth testing has stable ordering
        // instead of letting coplanar triangles z-fight.
        // Keep the original 128x128 workload and move it slightly behind
        // the reference triangle to avoid coplanar depth fighting.
        Transform.Translation = FVector3f(
            5.05f,
            (static_cast<float>(Column) - 63.5f) * GridSpacing,
            (static_cast<float>(Row) - 63.5f) * GridSpacing);
        Transform.Rotation = FRotator3f(90.0f, 0.0f, 0.0f);
        Transform.Scale = FVector3f(GridScale, GridScale, GridScale);
        return Transform;
    }


    bool ValidateTransformMath()
    {
        const auto IsNearlyEqual = [](const FVector3f& Actual, const FVector3f& Expected)
        {
            return (Actual - Expected).LengthSquared() <= 1.0e-5f;
        };

        const FVector3f Forward(1.0f, 0.0f, 0.0f);
        const FVector3f Right(0.0f, 1.0f, 0.0f);
        const FVector3f Up(0.0f, 0.0f, 1.0f);

        // Pin the public angle meanings independently of matrix conversion.
        const FRotator3f Pitch90(90.0f, 0.0f, 0.0f);
        const FRotator3f Yaw90(0.0f, 90.0f, 0.0f);
        const FRotator3f Roll90(0.0f, 0.0f, 90.0f);
        if (!IsNearlyEqual(FVector3f::RotateVector(Forward, Pitch90), Up)
            || !IsNearlyEqual(FVector3f::RotateVector(Right, Pitch90), Right)
            || !IsNearlyEqual(FVector3f::RotateVector(Up, Pitch90), -Forward)
            || !IsNearlyEqual(FVector3f::RotateVector(Forward, Yaw90), Right)
            || !IsNearlyEqual(FVector3f::RotateVector(Right, Yaw90), -Forward)
            || !IsNearlyEqual(FVector3f::RotateVector(Up, Yaw90), Up)
            || !IsNearlyEqual(FVector3f::RotateVector(Forward, Roll90), Forward)
            || !IsNearlyEqual(FVector3f::RotateVector(Right, Roll90), -Up)
            || !IsNearlyEqual(FVector3f::RotateVector(Up, Roll90), Right))
        {
            return false;
        }

        // Composition applies the local rotation first, then its parent.
        const FRotator3f LocalRotation(23.0f, -37.0f, 61.0f);
        const FRotator3f ParentRotation(-12.0f, 54.0f, 7.0f);
        const FRotator3f WorldRotation =
            FRotator3f::Compose(LocalRotation, ParentRotation);
        const FVector3f CompositionSample(0.5f, -1.0f, 2.0f);
        const FVector3f SequentiallyRotated = FVector3f::RotateVector(
            FVector3f::RotateVector(CompositionSample, LocalRotation), ParentRotation);
        if (!IsNearlyEqual(
                FVector3f::RotateVector(CompositionSample, WorldRotation),
                SequentiallyRotated))
        {
            return false;
        }

        FTransform3f Transform;
        Transform.Translation = FVector3f(5.0f, -2.0f, 3.0f);
        Transform.Rotation = FRotator3f(17.0f, 90.0f, -11.0f);
        Transform.Scale = FVector3f(2.0f, 3.0f, 4.0f);

        const FMatrix4x4f Matrix = Transform.ToMatrix();
        if (!Matrix.IsAffine())
            return false;

        const FVector3f Samples[] = {
            FVector3f::ZeroVector,
            Forward,
            Right,
            Up,
            FVector3f(0.25f, -0.75f, 1.5f)
        };
        for (const FVector3f& Sample : Samples)
        {
            if (!IsNearlyEqual(
                    Transform.TransformPosition(Sample),
                    Matrix.TransformPosition(Sample)))
            {
                return false;
            }
        }

        const FVector3f Vector(0.5f, -1.0f, 2.0f);
        return IsNearlyEqual(
            Transform.TransformVector(Vector),
            Matrix.TransformVector(Vector));
    }

    FString GetProjectShaderPath(const char* FileName)
    {
        const FString ProjectDirectory = FConfigSystem::Get().GetProjectDirectory();
        const FString ContentDirectory =
            FPaths::Combine(ProjectDirectory, FString("Content"));
        const FString ShaderDirectory =
            FPaths::Combine(ContentDirectory, FString("Shaders"));
        return FPaths::Combine(ShaderDirectory, FString(FileName));
    }

    void SetProjectShaderSourceMetadata(
        FShaderProgramSourceDesc& Desc,
        const char* SourceIdentity)
    {
        Desc.ShaderSourceIdentity = SourceIdentity;
        Desc.WorkingDirectory = FConfigSystem::Get().GetProjectDirectory();
        const FString ShaderDirectory =
            FPaths::Combine(
                FPaths::Combine(Desc.WorkingDirectory, FString("Content")),
                FString("Shaders"));
        Desc.IncludeDirectories.Add(ShaderDirectory);
    }


    FShaderProgramSourceDesc MakeComputeProgramSource()
    {
        FShaderProgramSourceDesc Desc;
        Desc.ComputeSourcePath = GetProjectShaderPath("RenderTestCompute.slang");
        Desc.ComputeEntryPoint = "CSMain";
        Desc.DebugName = "RenderTestComputeProgram";
        Desc.bKeepIntermediate = true;
        SetProjectShaderSourceMetadata(Desc, "RenderTestCompute.slang");
        return Desc;
    }

    // =========================================================================
    // Visual test fixtures
    // =========================================================================

    struct FVisualSolidVertex
    {
        float Position[3];
    };

    struct FVisualColorVertex
    {
        float Position[3];
        uint8_t Color[4];
    };

    struct FVisualMaterialVertex
    {
        float Position[3];
        float Normal[3];
        float UV0[2];
        float UV1[2];
        uint8_t Color[4];
    };

    struct FVisualTestImage
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        uint32_t RowPitch = 0;
        TArray<uint8_t> Pixels;
    };

    constexpr const char* VisualSolidVertexShader = R"(
        cbuffer SolidParams
        {
            float4 u_color;
            float4 u_rect;
            float4 u_depth;
        };

        struct VertexInput
        {
            float3 Position : POSITION;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(
                input.Position.xy * u_rect.zw + u_rect.xy,
                u_depth.x,
                1.0);
            return output;
        }
    )";

    constexpr const char* VisualSolidFragmentShader = R"(
        cbuffer SolidParams
        {
            float4 u_color;
            float4 u_rect;
            float4 u_depth;
        };

        struct PixelInput
        {
            float4 Position : SV_Position;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            return u_color;
        }
    )";

    constexpr const char* VisualVertexColorVertexShader = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float4 Color : COLOR0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.Color = input.Color;
            return output;
        }
    )";

    constexpr const char* VisualVertexColorFragmentShader = R"(
        struct PixelInput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            return input.Color;
        }
    )";

    // Diagnostic shader for the real stress-test vertex buffer. Its stride is
    // FRenderTestVertex (44 bytes), with COLOR0 stored at byte offset 40.
    // Bypassing the procedural material isolates vertex fetch and interpolation.
    constexpr const char* StressVertexColorVertexShader = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.Color = input.Color;
            return output;
        }
    )";

    constexpr const char* StressVertexColorFragmentShader = R"(
        struct PixelInput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            return input.Color;
        }
    )";

    constexpr const char* VisualMaterialVertexShader = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.Normal = input.Normal;
            output.UV0 = input.UV0;
            output.UV1 = input.UV1;
            output.Color = input.Color;
            return output;
        }
    )";

    constexpr const char* VisualMaterialFragmentShader = R"(
        Texture2D<float4> u_albedoTexture;
        SamplerState u_albedoSampler;
        Texture2D<float4> u_patternTexture;
        SamplerState u_patternSampler;

        cbuffer MaterialParams
        {
            float4 u_tint;
        };

        struct PixelInput
        {
            float4 Position : SV_Position;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            float4 albedo = u_albedoTexture.Sample(u_albedoSampler, input.UV0);
            float4 pattern = u_patternTexture.Sample(u_patternSampler, input.UV1);
            float3 normal = normalize(input.Normal);
            float shade = 0.5 + 0.5 * normal.z;
            float4 result;
            result.rgb = albedo.rgb * pattern.rgb * input.Color.rgb * u_tint.rgb * shade;
            result.a = 1.0;
            return result;
        }
    )";

    constexpr const char* VisualCrossStageVertexShader = R"(
        Texture2D<float4> u_vertexTexture : register(t0);
        SamplerState u_vertexSampler : register(s0);

        struct VertexInput
        {
            float3 Position : POSITION;
            float2 UV : TEXCOORD0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float2 UV : TEXCOORD0;
            float4 Tint : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.UV = input.UV;
            output.Tint = u_vertexTexture.SampleLevel(u_vertexSampler, input.UV, 0.0);
            return output;
        }
    )";

    constexpr const char* VisualCrossStageFragmentShader = R"(
        Texture2D<float4> u_fragmentTexture : register(t1);
        SamplerState u_fragmentSampler : register(s1);

        struct PixelInput
        {
            float4 Position : SV_Position;
            float2 UV : TEXCOORD0;
            float4 Tint : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            float4 baseColor = u_fragmentTexture.Sample(u_fragmentSampler, input.UV);
            return float4(baseColor.rgb * input.Tint.rgb, 1.0);
        }
    )";

    constexpr const char* VisualComputeBufferShader = R"(
        cbuffer ComputeParams
        {
            float4 u_bias;
        };

        RWStructuredBuffer<float4> u_input;
        RWStructuredBuffer<float4> u_output;

        [shader("compute")]
        [numthreads(64, 1, 1)]
        void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
        {
            uint index = dispatchThreadId.x;
            float4 value = u_input[index];
            u_output[index] = float4(
                value.x * 2.0 + u_bias.x,
                value.y * 2.0 + u_bias.y,
                value.z * 2.0 + u_bias.z,
                1.0);
        }
    )";

    constexpr const char* VisualComputeReadOnlyShader = R"(
        StructuredBuffer<float4> u_readOnlyInput;
        RWStructuredBuffer<float4> u_writeOnlyOutput;

        [shader("compute")]
        [numthreads(64, 1, 1)]
        void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
        {
            uint index = dispatchThreadId.x;
            float4 value = u_readOnlyInput[index];
            u_writeOnlyOutput[index] = float4(
                value.x + 1.0,
                value.y + 2.0,
                value.z + 3.0,
                1.0);
        }
    )";

    bool CreateVisualGraphicsProgram(
        IShaderProgramFactory& Factory,
        FRenderDevice& Device,
        const char* VertexSource,
        const char* FragmentSource,
        const char* DebugName,
        FShaderProgram& OutProgram)
    {
        FShaderProgramSourceDesc Source;
        Source.VertexSource = VertexSource;
        Source.FragmentSource = FragmentSource;
        Source.VertexEntryPoint = "VSMain";
        Source.FragmentEntryPoint = "PSMain";
        Source.DebugName = DebugName;
        Source.bKeepIntermediate = true;
        return Factory.CreateProgram(Device, Source, OutProgram) && OutProgram.IsValid();
    }

    bool CreateVisualComputeProgram(
        IShaderProgramFactory& Factory,
        FRenderDevice& Device,
        const char* ComputeSource,
        const char* DebugName,
        FShaderProgram& OutProgram)
    {
        FShaderProgramSourceDesc Source;
        Source.ComputeSource = ComputeSource;
        Source.ComputeEntryPoint = "CSMain";
        Source.DebugName = DebugName;
        Source.bKeepIntermediate = true;
        return Factory.CreateProgram(Device, Source, OutProgram) && OutProgram.IsValid();
    }

    bool MakeVisualUniform(const char* Name, FShaderUniform& OutUniform)
    {
        FShaderUniformDesc Desc;
        Desc.Name = Name;
        return OutUniform.Create(Desc);
    }

    bool GetVisualPixel(
        const FVisualTestImage& Image,
        uint32_t X, uint32_t Y,
        uint8_t OutRGBA[4])
    {
        if (X >= Image.Width || Y >= Image.Height
            || Image.Pixels.IsEmpty())
        {
            return false;
        }
        const size_t Offset = static_cast<size_t>(Y) * Image.RowPitch
            + static_cast<size_t>(X) * 4u;
        if (Offset + 4 > static_cast<size_t>(Image.Pixels.Num()))
            return false;
        std::memcpy(OutRGBA, Image.Pixels.GetData() + Offset, 4);
        return true;
    }

    bool CheckVisualPixel(
        const FVisualTestImage& Image,
        const char* TestName,
        const char* PointName,
        uint32_t X, uint32_t Y,
        uint8_t ExpectedR, uint8_t ExpectedG, uint8_t ExpectedB,
        int Tolerance)
    {
        uint8_t Pixel[4] = {0, 0, 0, 0};
        if (!GetVisualPixel(Image, X, Y, Pixel))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] {} failed: probe '{}' ({},{}) is outside the readback image.",
                TestName, PointName, X, Y);
            return false;
        }

        const int DiffR = std::abs(static_cast<int>(Pixel[0]) - static_cast<int>(ExpectedR));
        const int DiffG = std::abs(static_cast<int>(Pixel[1]) - static_cast<int>(ExpectedG));
        const int DiffB = std::abs(static_cast<int>(Pixel[2]) - static_cast<int>(ExpectedB));
        if (DiffR <= Tolerance && DiffG <= Tolerance && DiffB <= Tolerance)
            return true;

        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] {} failed at '{}' ({},{}): got RGB=({},{},{}), expected ~({},{},{}) tol={}.",
            TestName, PointName, X, Y,
            Pixel[0], Pixel[1], Pixel[2],
            ExpectedR, ExpectedG, ExpectedB, Tolerance);
        return false;
    }

    bool ReadbackVisualTarget(
        IRHIDevice& RHI,
        FTexture& ColorTexture,
        uint32_t Width,
        uint32_t Height,
        FVisualTestImage& OutImage)
    {
        IRHITexture* SourceTexture = ColorTexture.GetRHITexture();
        IRHICommandQueue* GraphicsQueue = RHI.GetCommandQueue(ERHICommandQueueType::Graphics);
        if (!SourceTexture || !GraphicsQueue)
            return false;

        constexpr uint32_t BytesPerPixel = 4;
        const uint32_t RowAlignment = std::max(
            1u, RHI.GetCapabilities().TextureTransferRowPitchAlignment);
        const uint64_t MinimumRowPitch = static_cast<uint64_t>(Width) * BytesPerPixel;
        const uint64_t RowPitch =
            ((MinimumRowPitch + RowAlignment - 1) / RowAlignment) * RowAlignment;
        const uint32_t SliceAlignment = std::max(
            1u, RHI.GetCapabilities().TextureTransferSlicePitchAlignment);
        const uint64_t MinimumSlicePitch = RowPitch * Height;
        const uint64_t SlicePitch =
            ((MinimumSlicePitch + SliceAlignment - 1) / SliceAlignment) * SliceAlignment;
        if (RowPitch > UINT32_MAX || SlicePitch > UINT32_MAX)
            return false;

        FRHITextureDataLayout Layout;
        Layout.RowPitch = static_cast<uint32_t>(RowPitch);
        Layout.SlicePitch = static_cast<uint32_t>(SlicePitch);

        FRHITextureRegion Region;
        Region.Width = Width;
        Region.Height = Height;
        Region.Depth = 1;

        FRHIBufferCreateDesc BufferDesc;
        BufferDesc.Size = SlicePitch;
        BufferDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
        BufferDesc.bHostReadable = true;
        BufferDesc.DebugName = "RenderTestVisualReadback";

        TUniquePtr<IRHIBuffer> ReadbackBuffer = RHI.CreateBuffer(BufferDesc);
        TUniquePtr<IRHICommandAllocator> Allocator =
            RHI.CreateCommandAllocator(ERHICommandQueueType::Graphics);
        if (!ReadbackBuffer.IsValid() || !Allocator.IsValid())
            return false;

        TUniquePtr<IRHICommandList> CommandList =
            RHI.CreateCommandList(ERHICommandQueueType::Graphics, *Allocator);
        TUniquePtr<IRHIFence> Fence = RHI.CreateFence();
        if (!CommandList.IsValid() || !Fence.IsValid() || !CommandList->Begin())
            return false;

        FRHIResourceBarrierDesc ToCopySource;
        ToCopySource.Resource = SourceTexture;
        ToCopySource.Before = ERHIResourceState::ShaderResource;
        ToCopySource.After = ERHIResourceState::CopySource;

        FRHIResourceBarrierDesc BackToShaderResource;
        BackToShaderResource.Resource = SourceTexture;
        BackToShaderResource.Before = ERHIResourceState::CopySource;
        BackToShaderResource.After = ERHIResourceState::ShaderResource;

        if (!CommandList->ResourceBarrier(&ToCopySource, 1)
            || !CommandList->CopyTextureToBuffer(
                *ReadbackBuffer, Layout, *SourceTexture, Region)
            || !CommandList->ResourceBarrier(&BackToShaderResource, 1)
            || !CommandList->End())
        {
            return false;
        }

        FRHIQueueSubmitDesc SubmitDesc;
        SubmitDesc.CommandLists.Add(CommandList.Get());

        // Readback stays on the graphics queue so the return transition to
        // ShaderResource is legal and remains ordered with subsequent render
        // passes. A copy queue can only transition to copy states / COMMON on D3D12.

        FRHIQueueFencePoint Signal;
        Signal.Fence = Fence.Get();
        Signal.Value = 1;
        SubmitDesc.Signals.Add(Signal);
        if (!RHIIsSuccess(GraphicsQueue->Submit(SubmitDesc)))
            return false;
        if (!RHIIsSuccess(Fence->Wait(1, UINT64_MAX)))
        {
            RHI.WaitIdle();
            return false;
        }

        OutImage.Width = Width;
        OutImage.Height = Height;
        OutImage.RowPitch = static_cast<uint32_t>(RowPitch);
        OutImage.Pixels.SetNum(static_cast<int32_t>(SlicePitch));
        return ReadbackBuffer->Readback(0, OutImage.Pixels.GetData(), SlicePitch);
    }

    constexpr std::array<FVisualSolidVertex, 6> MakeVisualFullscreenQuad()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}},
            {{ 1.0f,  1.0f, 0.0f}},
            {{ 1.0f,  1.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}},
            {{ 1.0f, -1.0f, 0.0f}}
        }};
    }

    constexpr std::array<FVisualColorVertex, 6> MakeVisualColorQuad()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}, {255, 0, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 255, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 255, 0, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 255, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 255, 255}},
            {{ 1.0f, -1.0f, 0.0f}, {255, 255, 255, 255}}
        }};
    }

    constexpr std::array<FVisualMaterialVertex, 6> MakeVisualMaterialQuad()
    {
        auto Vertex = [](float X, float Y, float U, float V) -> FVisualMaterialVertex
        {
            FVisualMaterialVertex Result{};
            Result.Position[0] = X;
            Result.Position[1] = Y;
            Result.Position[2] = 0.0f;
            Result.Normal[0] = 1.0f;
            Result.Normal[1] = 0.0f;
            Result.Normal[2] = 0.0f;
            Result.UV0[0] = U;
            Result.UV0[1] = V;
            Result.UV1[0] = U;
            Result.UV1[1] = V;
            Result.Color[0] = 128;
            Result.Color[1] = 128;
            Result.Color[2] = 128;
            Result.Color[3] = 255;
            return Result;
        };
        return {{
            Vertex(-1.0f,  1.0f, 0.0f, 0.0f),
            Vertex(-1.0f, -1.0f, 0.0f, 1.0f),
            Vertex( 1.0f,  1.0f, 1.0f, 0.0f),
            Vertex( 1.0f,  1.0f, 1.0f, 0.0f),
            Vertex(-1.0f, -1.0f, 0.0f, 1.0f),
            Vertex( 1.0f, -1.0f, 1.0f, 1.0f)
        }};
    }

    constexpr std::array<FVisualColorVertex, 6> MakeVisualCrossStageQuad()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}, {0, 0, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 0, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 0, 0, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 0, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 0, 255}},
            {{ 1.0f, -1.0f, 0.0f}, {0, 0, 0, 255}}
        }};
    }

    // Shared vertex layout helper for the cross-stage quad: Position + UV.
    struct FVisualCrossStageVertex
    {
        float Position[3];
        float UV[2];
    };

    constexpr std::array<FVisualCrossStageVertex, 6> MakeVisualCrossStageVertices()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}, {0.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}, {0.0f, 1.0f}},
            {{ 1.0f,  1.0f, 0.0f}, {1.0f, 0.0f}},
            {{ 1.0f,  1.0f, 0.0f}, {1.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}, {0.0f, 1.0f}},
            {{ 1.0f, -1.0f, 0.0f}, {1.0f, 1.0f}}
        }};
    }

    constexpr std::array<FVisualSolidVertex, 6> MakeVisualWindingTriangles()
    {
        // Left triangle is counter-clockwise in NDC (positive signed area with
        // +Y up). Right triangle uses the opposite winding for culling checks.
        return {{
            {{-0.9f,  0.9f, 0.0f}},
            {{-0.9f, -0.9f, 0.0f}},
            {{-0.1f, -0.9f, 0.0f}},
            {{ 0.9f,  0.9f, 0.0f}},
            {{ 0.9f, -0.9f, 0.0f}},
            {{ 0.1f, -0.9f, 0.0f}}
        }};
    }

    constexpr uint32_t VisualTestTargetWidth = 256;
    constexpr uint32_t VisualTestTargetHeight = 256;

    bool CreateVisualVertexBuffer(
        FRenderDevice& Device,
        FVertexBuffer& OutBuffer,
        const char* DebugName,
        const void* Data,
        uint32_t DataSize,
        uint16_t Stride,
        std::initializer_list<FRenderVertexAttribute> Attributes)
    {
        FRenderVertexBufferDesc Desc;
        Desc.DebugName = DebugName;
        Desc.Size = DataSize;
        Desc.Layout.Stride = Stride;
        for (const FRenderVertexAttribute& Attribute : Attributes)
        {
            if (Desc.Layout.AttributeCount >= FRenderVertexLayout::MaxAttributes)
                return false;
            Desc.Layout.Attributes[Desc.Layout.AttributeCount++] = Attribute;
        }
        return OutBuffer.Create(Device, Desc, Data);
    }

    bool CreateVisualColorTexture(
        FRenderDevice& Device,
        FTexture& OutTexture,
        uint8_t R, uint8_t G, uint8_t B, uint8_t A)
    {
        FTextureDesc Desc;
        Desc.Width = 1;
        Desc.Height = 1;
        Desc.Depth = 1;
        Desc.Format = EPixelFormat::RGBA8;
        if (!OutTexture.Create(Device, Desc))
            return false;
        const std::array<uint8_t, 4> Texel{{R, G, B, A}};
        return OutTexture.Update(0, 0, 0, 1, 1, Texel.data(),
            static_cast<uint32_t>(Texel.size()));
    }

    struct FVisualTestRunner
    {
        FRenderDevice& Device;
        IShaderProgramFactory& Factory;
        IRHIDevice& RHI;
        FRenderTargetResource Target;

        FShaderProgram SolidProgram;
        FShaderProgram VertexColorProgram;
        FShaderProgram MaterialProgram;
        FShaderProgram CrossStageProgram;

        FVertexBuffer FullscreenSolidVB;
        FVertexBuffer ColorQuadVB;
        FVertexBuffer MaterialQuadVB;
        FVertexBuffer CrossStageVB;

        FShaderUniform ColorUniform;
        FShaderUniform RectUniform;
        FShaderUniform DepthUniform;
        FShaderUniform TintUniform;
        FShaderUniform AlbedoSamplerUniform;
        FShaderUniform PatternSamplerUniform;
        FShaderUniform VertexSamplerUniform;
        FShaderUniform FragmentSamplerUniform;

        bool bSolidProgramValid = false;
        bool bVertexColorProgramValid = false;
        bool bMaterialProgramValid = false;
        bool bCrossStageProgramValid = false;
        bool bFullscreenSolidVBValid = false;
        bool bColorQuadVBValid = false;
        bool bMaterialQuadVBValid = false;
        bool bCrossStageVBValid = false;
        bool bSolidUniformsValid = false;
        bool bMaterialUniformsValid = false;
        bool bCrossStageUniformsValid = false;

        int32_t Passed = 0;
        int32_t Failed = 0;

        FVisualTestRunner(
            FRenderDevice& InDevice,
            IShaderProgramFactory& InFactory,
            IRHIDevice& InRHI)
            : Device(InDevice), Factory(InFactory), RHI(InRHI)
        {
        }

        bool Initialize()
        {
            FRenderTargetResourceDesc TargetDesc;
            TargetDesc.Width = VisualTestTargetWidth;
            TargetDesc.Height = VisualTestTargetHeight;
            TargetDesc.ColorFormat = EPixelFormat::RGBA8;
            if (!Target.Create(Device, TargetDesc))
            {
                TELOS_LOG(LogCore, Error,
                    "[RenderTest/Visual] Failed to create the {}x{} offscreen visual target.",
                    VisualTestTargetWidth, VisualTestTargetHeight);
                return false;
            }

            bSolidProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualSolidVertexShader, VisualSolidFragmentShader,
                "RenderTestVisualSolidProgram", SolidProgram);
            bVertexColorProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualVertexColorVertexShader, VisualVertexColorFragmentShader,
                "RenderTestVisualVertexColorProgram", VertexColorProgram);
            bMaterialProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualMaterialVertexShader, VisualMaterialFragmentShader,
                "RenderTestVisualMaterialProgram", MaterialProgram);
            bCrossStageProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualCrossStageVertexShader, VisualCrossStageFragmentShader,
                "RenderTestVisualCrossStageProgram", CrossStageProgram);

            if (!bSolidProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Solid fixture program creation failed.");
            if (!bVertexColorProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Vertex-color fixture program creation failed.");
            if (!bMaterialProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Material fixture program creation failed.");
            if (!bCrossStageProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Cross-stage fixture program creation failed.");

            constexpr auto FullscreenVertices = MakeVisualFullscreenQuad();
            bFullscreenSolidVBValid = CreateVisualVertexBuffer(
                Device, FullscreenSolidVB, "RenderTestVisualFullscreenSolidVB",
                FullscreenVertices.data(), static_cast<uint32_t>(sizeof(FullscreenVertices)),
                static_cast<uint16_t>(sizeof(FVisualSolidVertex)),
                {{
                    ERenderVertexElement::Position,
                    ERenderVertexFormat::Float3,
                    static_cast<uint16_t>(offsetof(FVisualSolidVertex, Position))
                }});

            constexpr auto ColorVertices = MakeVisualColorQuad();
            bColorQuadVBValid = CreateVisualVertexBuffer(
                Device, ColorQuadVB, "RenderTestVisualColorQuadVB",
                ColorVertices.data(), static_cast<uint32_t>(sizeof(ColorVertices)),
                static_cast<uint16_t>(sizeof(FVisualColorVertex)),
                {
                    { ERenderVertexElement::Position, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualColorVertex, Position)) },
                    { ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
                      static_cast<uint16_t>(offsetof(FVisualColorVertex, Color)) }
                });

            constexpr auto MaterialVertices = MakeVisualMaterialQuad();
            bMaterialQuadVBValid = CreateVisualVertexBuffer(
                Device, MaterialQuadVB, "RenderTestVisualMaterialQuadVB",
                MaterialVertices.data(), static_cast<uint32_t>(sizeof(MaterialVertices)),
                static_cast<uint16_t>(sizeof(FVisualMaterialVertex)),
                {
                    { ERenderVertexElement::Position, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, Position)) },
                    { ERenderVertexElement::Normal, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, Normal)) },
                    { ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, UV0)) },
                    { ERenderVertexElement::TexCoord1, ERenderVertexFormat::Float2,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, UV1)) },
                    { ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, Color)) }
                });

            constexpr auto CrossStageVertices = MakeVisualCrossStageVertices();
            bCrossStageVBValid = CreateVisualVertexBuffer(
                Device, CrossStageVB, "RenderTestVisualCrossStageVB",
                CrossStageVertices.data(), static_cast<uint32_t>(sizeof(CrossStageVertices)),
                static_cast<uint16_t>(sizeof(FVisualCrossStageVertex)),
                {
                    { ERenderVertexElement::Position, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualCrossStageVertex, Position)) },
                    { ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
                      static_cast<uint16_t>(offsetof(FVisualCrossStageVertex, UV)) }
                });

            if (!bFullscreenSolidVBValid || !bColorQuadVBValid
                || !bMaterialQuadVBValid || !bCrossStageVBValid)
            {
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Failed to create one or more visual test vertex buffers.");
            }

            bSolidUniformsValid = MakeVisualUniform("u_color", ColorUniform)
                && MakeVisualUniform("u_rect", RectUniform)
                && MakeVisualUniform("u_depth", DepthUniform);
            bMaterialUniformsValid = MakeVisualUniform("u_tint", TintUniform)
                && MakeVisualUniform("u_albedoSampler", AlbedoSamplerUniform)
                && MakeVisualUniform("u_patternSampler", PatternSamplerUniform);
            bCrossStageUniformsValid = MakeVisualUniform("u_vertexSampler", VertexSamplerUniform)
                && MakeVisualUniform("u_fragmentSampler", FragmentSamplerUniform);
            if (!bSolidUniformsValid || !bMaterialUniformsValid || !bCrossStageUniformsValid)
            {
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Failed to create one or more visual test uniform bindings.");
                return false;
            }
            return true;
        }

        bool Readback(FVisualTestImage& OutImage)
        {
            FTexture* ColorTexture = Target.GetColorTexture();
            return ColorTexture
                && ReadbackVisualTarget(RHI, *ColorTexture,
                    VisualTestTargetWidth, VisualTestTargetHeight, OutImage);
        }

        void Report(const char* TestName, bool bPassed)
        {
            if (bPassed)
            {
                ++Passed;
            }
            else
            {
                ++Failed;
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] {} failed.", TestName);
            }
        }
    };

    bool RunVisualVertexColorTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bVertexColorProgramValid || !Runner.bColorQuadVBValid)
            return false;

        FVisualTestImage Image;
        bool bOk = true;
        if (!Runner.Target.BeginFrame())
            return false;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;

        FRenderPipelineState State;
        State.CullMode = ERenderCullMode::None;
        State.bDepthTest = false;
        State.bDepthWrite = false;
        Pass->SetPipelineState(State);
        if (!Pass->BindVertexBuffer(Runner.ColorQuadVB)
            || !Pass->BindProgram(Runner.VertexColorProgram)
            || !Pass->Draw(6))
            bOk = false;
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;

        // Piecewise-linear color quad: red top-left, green top-right, blue
        // bottom-left, white bottom-right. The center lies on the diagonal
        // between blue and green, validating UNorm8x4 conversion and interpolation.
        if (!CheckVisualPixel(Image, "VertexColor", "top-left", 2, 2, 250, 2, 2, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "top-right", 253, 2, 0, 253, 2, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "bottom-left", 2, 253, 0, 2, 253, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "bottom-right", 253, 253, 250, 253, 253, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "center", 128, 128, 0, 128, 128, 4)) bOk = false;
        return bOk;
    }

    bool RunVisualStressVertexColorTest(
        FVisualTestRunner& Runner,
        const TSharedPtr<FVertexBuffer>& StressVertexBuffer,
        const TSharedPtr<FIndexBuffer>& StressIndexBuffer)
    {
        if (!StressVertexBuffer.IsValid() || !StressIndexBuffer.IsValid())
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Stress vertex-color diagnostic is missing its source buffers.");
            return false;
        }

        TSharedPtr<FShaderProgram> Program = MakeShared<FShaderProgram>();
        if (!CreateVisualGraphicsProgram(
                Runner.Factory, Runner.Device,
                StressVertexColorVertexShader, StressVertexColorFragmentShader,
                "RenderTestStressVertexColorPassthroughProgram", *Program))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Stress vertex-color passthrough program creation failed.");
            return false;
        }

        FVisualTestImage Image;
        if (!Runner.Target.BeginFrame())
            return false;

        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
        {
            Runner.Target.EndFrame();
            return false;
        }

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
        {
            Runner.Target.EndFrame();
            return false;
        }

        FRenderPipelineState State;
        State.CullMode = ERenderCullMode::None;
        State.bDepthTest = false;
        State.bDepthWrite = false;
        State.bBlendEnabled = false;
        Pass->SetPipelineState(State);

        // Draw the first indexed triangle from the exact vertex and index
        // buffers used by the 16,384-primitive scene. This preserves the real
        // 44-byte vertex stride and COLOR0 byte offset instead of testing a
        // smaller synthetic vertex structure.
        const bool bDrawSucceeded =
            Pass->BindVertexBuffer(StressVertexBuffer)
            && Pass->BindIndexBuffer(StressIndexBuffer)
            && Pass->BindProgram(Program)
            && Pass->DrawIndexed(3, 0);
        const bool bPassEnded = Pass->End();
        const bool bFrameEnded = Runner.Target.EndFrame();
        if (!bDrawSucceeded || !bPassEnded || !bFrameEnded || !Runner.Readback(Image))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Stress vertex-color passthrough draw/readback failed.");
            return false;
        }

        uint32_t ColoredPixels = 0;
        uint32_t RedDominantPixels = 0;
        uint32_t GreenDominantPixels = 0;
        uint32_t BlueDominantPixels = 0;
        uint8_t MinRGB[3] = {255, 255, 255};
        uint8_t MaxRGB[3] = {0, 0, 0};

        for (uint32_t Y = 0; Y < Image.Height; ++Y)
        {
            for (uint32_t X = 0; X < Image.Width; ++X)
            {
                uint8_t Pixel[4] = {};
                if (!GetVisualPixel(Image, X, Y, Pixel))
                    return false;
                if (std::max({Pixel[0], Pixel[1], Pixel[2]}) <= 8)
                    continue;

                ++ColoredPixels;
                for (uint32_t Channel = 0; Channel < 3; ++Channel)
                {
                    MinRGB[Channel] = std::min(MinRGB[Channel], Pixel[Channel]);
                    MaxRGB[Channel] = std::max(MaxRGB[Channel], Pixel[Channel]);
                }

                if (static_cast<uint32_t>(Pixel[0]) > static_cast<uint32_t>(Pixel[1]) + 16
                    && static_cast<uint32_t>(Pixel[0]) > static_cast<uint32_t>(Pixel[2]) + 16)
                {
                    ++RedDominantPixels;
                }
                if (static_cast<uint32_t>(Pixel[1]) > static_cast<uint32_t>(Pixel[0]) + 16
                    && static_cast<uint32_t>(Pixel[1]) > static_cast<uint32_t>(Pixel[2]) + 16)
                {
                    ++GreenDominantPixels;
                }
                if (static_cast<uint32_t>(Pixel[2]) > static_cast<uint32_t>(Pixel[0]) + 16
                    && static_cast<uint32_t>(Pixel[2]) > static_cast<uint32_t>(Pixel[1]) + 16)
                {
                    ++BlueDominantPixels;
                }
            }
        }

        const bool bPassed = ColoredPixels >= 1000
            && RedDominantPixels >= 25
            && GreenDominantPixels >= 25
            && BlueDominantPixels >= 25;
        if (!bPassed)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] StressVertexColorPassthrough failed: pixels={}, "
                "RGB range R={}..{}, G={}..{}, B={}..{}, dominant pixels R={} G={} B={}.",
                ColoredPixels,
                MinRGB[0], MaxRGB[0], MinRGB[1], MaxRGB[1], MinRGB[2], MaxRGB[2],
                RedDominantPixels, GreenDominantPixels, BlueDominantPixels);
        }

        return bPassed;
    }

    bool RunVisualDepthTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bFullscreenSolidVBValid
            || !Runner.bSolidUniformsValid)
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> Red{{1.0f, 0.0f, 0.0f, 1.0f}};
        const std::array<float, 4> Green{{0.0f, 1.0f, 0.0f, 1.0f}};
        const std::array<float, 4> Blue{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> Yellow{{1.0f, 1.0f, 0.0f, 1.0f}};
        const std::array<float, 4> DepthNear{{0.25f, 0.0f, 0.0f, 0.0f}};
        const std::array<float, 4> DepthMid{{0.50f, 0.0f, 0.0f, 0.0f}};
        const std::array<float, 4> DepthMidUpper{{0.55f, 0.0f, 0.0f, 0.0f}};
        const std::array<float, 4> DepthFar{{0.75f, 0.0f, 0.0f, 0.0f}};

        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass || !Runner.Target.BeginFrame())
            return false;

        // Scene A: LessEqual depth ordering with depth writes.
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = true;
            State.bDepthWrite = true;
            State.DepthCompare = ERenderDepthCompare::LessEqual;
            Pass->SetPipelineState(State);

            const auto DrawSolid = [&](const std::array<float, 4>& Color,
                                       const std::array<float, 4>& Depth) -> bool
            {
                return Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                    && Pass->BindProgram(Runner.SolidProgram)
                    && Pass->SetUniform(Runner.ColorUniform, Color.data(), 1)
                    && Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                    && Pass->SetUniform(Runner.DepthUniform, Depth.data(), 1)
                    && Pass->Draw(6);
            };

            if (!DrawSolid(Red, DepthFar)) bOk = false;
            if (!DrawSolid(Green, DepthNear)) bOk = false;
            if (!DrawSolid(Blue, DepthMid)) bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "DepthOrder", "center", 128, 128, 0, 255, 0, 2))
            bOk = false;

        // Scene B1: Greater compare rejects the nearer fragment.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = true;
            State.bDepthWrite = true;
            State.DepthCompare = ERenderDepthCompare::LessEqual;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            State.bDepthTest = true;
            State.bDepthWrite = false;
            State.DepthCompare = ERenderDepthCompare::Greater;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Green.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthNear.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "DepthGreaterReject", "center", 128, 128, 255, 0, 0, 2))
            bOk = false;

        // Scene B2: Greater accepts farther fragments and depth writes stay off.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = true;
            State.bDepthWrite = true;
            State.DepthCompare = ERenderDepthCompare::LessEqual;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            State.bDepthTest = true;
            State.bDepthWrite = false;
            State.DepthCompare = ERenderDepthCompare::Greater;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Blue.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthFar.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Yellow.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMidUpper.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "DepthGreaterAcceptNoWrite", "center", 128, 128, 255, 255, 0, 2))
            bOk = false;
        return bOk;
    }

    bool RunVisualBlendTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bFullscreenSolidVBValid
            || !Runner.bSolidUniformsValid)
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> White{{1.0f, 1.0f, 1.0f, 1.0f}};
        const std::array<float, 4> RedHalf{{1.0f, 0.0f, 0.0f, 0.5f}};
        const std::array<float, 4> BlueHalf{{0.0f, 0.0f, 1.0f, 0.5f}};
        const std::array<float, 4> Source{{0.25f, 0.75f, 0.5f, 1.0f}};
        const std::array<float, 4> DepthMid{{0.5f, 0.0f, 0.0f, 0.0f}};

        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;

        // Write masks via explicit per-target blend state.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            FRenderBlendAttachmentState Blend;
            Blend.bEnabled = false;
            Blend.WriteMask = ERenderColorWriteMask::Red | ERenderColorWriteMask::Blue;
            State.ColorBlendStates.Add(Blend);
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, White.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "BlendWriteMask", "center", 128, 128, 255, 0, 255, 2))
            bOk = false;

        // Straight-alpha compositing across two draws.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            FRenderBlendAttachmentState Blend;
            Blend.bEnabled = true;
            Blend.SourceColor = ERenderBlendFactor::SourceAlpha;
            Blend.DestinationColor = ERenderBlendFactor::OneMinusSourceAlpha;
            Blend.ColorOperation = ERenderBlendOperation::Add;
            Blend.SourceAlpha = ERenderBlendFactor::One;
            Blend.DestinationAlpha = ERenderBlendFactor::OneMinusSourceAlpha;
            Blend.AlphaOperation = ERenderBlendOperation::Add;
            Blend.WriteMask = ERenderColorWriteMask::All;
            State.ColorBlendStates.Add(Blend);
            Pass->SetPipelineState(State);

            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, RedHalf.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, BlueHalf.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "BlendAlpha", "center", 128, 128, 64, 0, 128, 4))
            bOk = false;

        struct FBlendOpCase
        {
            const char* Name;
            ERenderBlendOperation Operation;
            uint8_t R;
            uint8_t G;
            uint8_t B;
        };
        const FBlendOpCase OpCases[] = {
            { "Subtract", ERenderBlendOperation::Subtract, 0, 64, 0 },
            { "ReverseSubtract", ERenderBlendOperation::ReverseSubtract, 64, 0, 0 },
            { "Minimum", ERenderBlendOperation::Minimum, 64, 128, 128 },
            { "Maximum", ERenderBlendOperation::Maximum, 128, 191, 128 }
        };
        for (const FBlendOpCase& Case : OpCases)
        {
            if (!Runner.Target.BeginFrame())
                return false;
            Pass->SetClearColor(FLinearColor(0.5f, 0.5f, 0.5f, 1.0f));
            if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
                return false;
            {
                FRenderPipelineState State;
                State.CullMode = ERenderCullMode::None;
                State.bDepthTest = false;
                State.bDepthWrite = false;
                FRenderBlendAttachmentState Blend;
                Blend.bEnabled = true;
                Blend.SourceColor = ERenderBlendFactor::One;
                Blend.DestinationColor = ERenderBlendFactor::One;
                Blend.ColorOperation = Case.Operation;
                Blend.SourceAlpha = ERenderBlendFactor::One;
                Blend.DestinationAlpha = ERenderBlendFactor::Zero;
                Blend.AlphaOperation = ERenderBlendOperation::Add;
                Blend.WriteMask = ERenderColorWriteMask::All;
                State.ColorBlendStates.Add(Blend);
                Pass->SetPipelineState(State);
                if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                    || !Pass->BindProgram(Runner.SolidProgram)
                    || !Pass->SetUniform(Runner.ColorUniform, Source.data(), 1)
                    || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                    || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                    || !Pass->Draw(6))
                    bOk = false;
            }
            if (!Pass->End() || !Runner.Target.EndFrame())
                bOk = false;
            if (!bOk || !Runner.Readback(Image))
                return false;
            if (!CheckVisualPixel(Image, "BlendOp", Case.Name, 128, 128,
                    Case.R, Case.G, Case.B, 3))
                bOk = false;
        }
        return bOk;
    }

    bool RunVisualCullTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bSolidUniformsValid)
            return false;

        constexpr auto Vertices = MakeVisualWindingTriangles();
        FVertexBuffer TriangleVB;
        if (!CreateVisualVertexBuffer(
                Runner.Device, TriangleVB, "RenderTestVisualWindingTrianglesVB",
                Vertices.data(), static_cast<uint32_t>(sizeof(Vertices)),
                static_cast<uint16_t>(sizeof(FVisualSolidVertex)),
                {{
                    ERenderVertexElement::Position,
                    ERenderVertexFormat::Float3,
                    static_cast<uint16_t>(offsetof(FVisualSolidVertex, Position))
                }}))
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> Red{{1.0f, 0.0f, 0.0f, 1.0f}};
        const std::array<float, 4> DepthMid{{0.5f, 0.0f, 0.0f, 0.0f}};

        struct FCullCase
        {
            const char* Name;
            ERenderCullMode CullMode;
            ERenderFrontFace FrontFace;
            bool bLeftVisible;
            bool bRightVisible;
        };
        const FCullCase Cases[] = {
            { "NoCull", ERenderCullMode::None,
              ERenderFrontFace::CounterClockwise, true, true },
            { "CullCCW", ERenderCullMode::CounterClockwise,
              ERenderFrontFace::CounterClockwise, false, true },
            { "CullCW", ERenderCullMode::Clockwise,
              ERenderFrontFace::CounterClockwise, true, false },
            { "CullCWFrontCW", ERenderCullMode::Clockwise,
              ERenderFrontFace::Clockwise, true, false }
        };

        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;
        bool bOk = true;
        FVisualTestImage Image;
        for (const FCullCase& Case : Cases)
        {
            if (!Runner.Target.BeginFrame())
                return false;
            Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
            if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
                return false;
            {
                FRenderPipelineState State;
                State.CullMode = Case.CullMode;
                State.FrontFace = Case.FrontFace;
                State.bDepthTest = false;
                State.bDepthWrite = false;
                Pass->SetPipelineState(State);
                if (!Pass->BindVertexBuffer(TriangleVB)
                    || !Pass->BindProgram(Runner.SolidProgram)
                    || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                    || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                    || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                    || !Pass->Draw(6))
                    bOk = false;
            }
            if (!Pass->End() || !Runner.Target.EndFrame())
                bOk = false;
            if (!bOk || !Runner.Readback(Image))
                return false;
            const uint8_t LeftR = Case.bLeftVisible ? 255 : 0;
            const uint8_t RightR = Case.bRightVisible ? 255 : 0;
            if (!CheckVisualPixel(Image, "Cull", Case.Name, 64, 192, LeftR, 0, 0, 2))
                bOk = false;
            if (!CheckVisualPixel(Image, "Cull", Case.Name, 192, 192, RightR, 0, 0, 2))
                bOk = false;
        }
        return bOk;
    }

    bool RunVisualMaterialTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bMaterialProgramValid || !Runner.bMaterialQuadVBValid
            || !Runner.bMaterialUniformsValid)
            return false;

        FTexture AlbedoTexture;
        FTexture PatternTexture;
        if (!CreateVisualColorTexture(Runner.Device, AlbedoTexture, 255, 255, 128, 255)
            || !CreateVisualColorTexture(Runner.Device, PatternTexture, 255, 128, 255, 255))
            return false;

        const std::array<float, 4> Tint{{1.0f, 0.5f, 1.0f, 1.0f}};
        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass || !Runner.Target.BeginFrame())
            return false;

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.MaterialQuadVB)
                || !Pass->BindProgram(Runner.MaterialProgram)
                || !Pass->SetUniform(Runner.TintUniform, Tint.data(), 1)
                || !Pass->BindTexture(0, Runner.AlbedoSamplerUniform, AlbedoTexture)
                || !Pass->BindTexture(0, Runner.PatternSamplerUniform, PatternTexture)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;

        // albedo * pattern * vertex color(0.5) * tint(1,0.5,1) * normal shade(0.5)
        if (!CheckVisualPixel(Image, "Material", "center", 128, 128, 64, 16, 32, 4))
            bOk = false;
        if (!CheckVisualPixel(Image, "Material", "top-left", 32, 32, 64, 16, 32, 4))
            bOk = false;
        if (!CheckVisualPixel(Image, "Material", "bottom-right", 224, 224, 64, 16, 32, 4))
            bOk = false;
        return bOk;
    }

    bool RunVisualCrossStageTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bCrossStageProgramValid || !Runner.bCrossStageVBValid
            || !Runner.bCrossStageUniformsValid)
            return false;

        FTexture VertexTexture;
        FTexture FragmentTexture;
        if (!CreateVisualColorTexture(Runner.Device, VertexTexture, 255, 128, 64, 255)
            || !CreateVisualColorTexture(Runner.Device, FragmentTexture, 128, 255, 128, 255))
            return false;

        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass || !Runner.Target.BeginFrame())
            return false;

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.CrossStageVB)
                || !Pass->BindProgram(Runner.CrossStageProgram)
                || !Pass->BindTexture(0, Runner.VertexSamplerUniform, VertexTexture)
                || !Pass->BindTexture(0, Runner.FragmentSamplerUniform, FragmentTexture)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;

        if (!CheckVisualPixel(Image, "CrossStageTexture", "center", 128, 128, 128, 128, 32, 3))
            bOk = false;
        if (!CheckVisualPixel(Image, "CrossStageTexture", "corner", 64, 64, 128, 128, 32, 3))
            bOk = false;
        return bOk;
    }

    bool RunVisualViewportAndLoadTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bFullscreenSolidVBValid
            || !Runner.bSolidUniformsValid)
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> TopLeftRect{{-0.5f, 0.5f, 0.5f, 0.5f}};
        const std::array<float, 4> Red{{1.0f, 0.0f, 0.0f, 1.0f}};
        const std::array<float, 4> Blue{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> DepthMid{{0.5f, 0.0f, 0.0f, 0.0f}};

        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;
        bool bOk = true;
        FVisualTestImage Image;

        // Viewport sub-rect placement and scissor clipping. Initialize the
        // whole target first so pixels outside the viewport are deterministic.
        if (!Runner.Target.BeginFrame())
            return false;
        const FIntRect SubRect(64, 64, 128, 128);
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true)
            || !Pass->End()
            || !Pass->Begin(Runner.Target, SubRect, false))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "Viewport", "center", 128, 128, 255, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "left-outside", 32, 128, 0, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "right-outside", 224, 128, 0, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "top-outside", 128, 32, 0, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "bottom-outside", 128, 224, 0, 0, 0, 2))
            bOk = false;

        // Second pass with LoadOp Load must preserve the previous color.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true)
            || !Pass->End())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), false))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, TopLeftRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "LoadPass", "drawn", 64, 64, 255, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "LoadPass", "preserved-top-right", 192, 64, 0, 0, 255, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "LoadPass", "preserved-bottom-left", 64, 192, 0, 0, 255, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "LoadPass", "preserved-bottom-right", 192, 192, 0, 0, 255, 2))
            bOk = false;

        // A clear scoped to a viewport sub-rect must not clobber pixels outside it.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true)
            || !Pass->End())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, SubRect, true)
            || !Pass->End())
            return false;
        if (!Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "SubrectClear", "cleared-inside", 128, 128, 0, 255, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "SubrectClear", "preserved-outside", 32, 32, 0, 0, 255, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "SubrectClear", "preserved-far-corner", 224, 224, 0, 0, 255, 2))
            bOk = false;
        return bOk;
    }

    bool RunVisualComputeBuffersTest(FVisualTestRunner& Runner)
    {
        bool bComputeSupported = false;
        const FRHIDeviceCapabilities Caps = Runner.RHI.GetCapabilities();
        bComputeSupported = Caps.bComputeShaders;
        if (!bComputeSupported)
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderTest/Visual] Compute shaders are unsupported; compute visual tests skipped.");
            return true;
        }

        FShaderProgram Program;
        if (!CreateVisualComputeProgram(
                Runner.Factory, Runner.Device, VisualComputeBufferShader,
                "RenderTestVisualComputeBuffersProgram", Program))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute multi-buffer fixture program creation failed.");
            return false;
        }

        constexpr uint32_t ElementCount = 64;
        constexpr uint32_t ElementSize = static_cast<uint32_t>(sizeof(float) * 4);
        constexpr uint32_t BufferSize = ElementCount * ElementSize;
        std::array<float, ElementCount * 4> InputValues{};
        for (uint32_t Index = 0; Index < ElementCount; ++Index)
        {
            InputValues[Index * 4 + 0] = static_cast<float>(Index);
            InputValues[Index * 4 + 1] = static_cast<float>(Index + 1);
            InputValues[Index * 4 + 2] = static_cast<float>(Index + 2);
            InputValues[Index * 4 + 3] = 0.0f;
        }

        FRHIStorageBufferDesc InputDesc;
        InputDesc.Size = BufferSize;
        InputDesc.DebugName = "RenderTestVisualComputeInput";
        FRHIStorageBufferDesc OutputDesc;
        OutputDesc.Size = BufferSize;
        OutputDesc.DebugName = "RenderTestVisualComputeOutput";

        FStorageBuffer InputBuffer;
        FStorageBuffer OutputBuffer;
        if (!InputBuffer.Create(Runner.Device, InputDesc, InputValues.data())
            || !OutputBuffer.Create(Runner.Device, OutputDesc))
            return false;

        FShaderUniform BiasUniform;
        if (!MakeVisualUniform("u_bias", BiasUniform))
            return false;
        const std::array<float, 4> Bias{{0.5f, 1.0f, -0.5f, 0.0f}};

        const FShaderProgramParameter* InputParameter = Program.FindParameter("u_input");
        const FShaderProgramParameter* OutputParameter = Program.FindParameter("u_output");
        if (!InputParameter || !OutputParameter)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute multi-buffer program is missing storage buffer reflection.");
            return false;
        }

        bool bDispatchOk = true;
        {
            FComputePass PassObject;
            if (!PassObject.Create(Runner.Device, "RenderTestVisualComputeBuffersPass")
                || !PassObject.Begin()
                || !PassObject.BindProgram(Program))
                bDispatchOk = false;
            if (bDispatchOk)
            {
                bDispatchOk = PassObject.SetUniform(BiasUniform, Bias.data(), 1)
                    && PassObject.BindStorageBuffer(
                        InputParameter->RegisterSpace, InputParameter->BindingIndex,
                        InputBuffer, ERHIAccess::Read)
                    && PassObject.BindStorageBuffer(
                        OutputParameter->RegisterSpace, OutputParameter->BindingIndex,
                        OutputBuffer, ERHIAccess::ReadWrite)
                    && PassObject.Dispatch(1, 1, 1)
                    && PassObject.End();
            }
            // Destroy waits for the dispatch fence before releasing the command
            // list and descriptor sets. Readback below must not race the GPU write.
            PassObject.Destroy();
        }
        if (!bDispatchOk)
            return false;

        std::array<float, ElementCount * 4> OutputValues{};
        if (!OutputBuffer.Readback(0, OutputValues.data(), BufferSize))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute output storage buffer readback failed.");
            return false;
        }

        const auto CheckElement = [&](uint32_t Index) -> bool
        {
            const float Expected[4] = {
                static_cast<float>(Index) * 2.0f + 0.5f,
                static_cast<float>(Index + 1) * 2.0f + 1.0f,
                static_cast<float>(Index + 2) * 2.0f - 0.5f,
                1.0f
            };
            for (uint32_t Channel = 0; Channel < 4; ++Channel)
            {
                if (std::abs(OutputValues[Index * 4 + Channel] - Expected[Channel]) > 1.0e-4f)
                {
                    TELOS_LOG(LogCore, Error,
                        "[RenderTest/Visual] ComputeBuffers mismatch at element {} channel {}: got {}, expected {}.",
                        Index, Channel, OutputValues[Index * 4 + Channel], Expected[Channel]);
                    return false;
                }
            }
            return true;
        };

        bool bOk = true;
        for (uint32_t Index : { 0u, 1u, 17u, 63u })
            if (!CheckElement(Index))
                bOk = false;
        return bOk;
    }

    bool RunVisualComputeReadOnlyBufferTest(FVisualTestRunner& Runner)
    {
        const FRHIDeviceCapabilities Caps = Runner.RHI.GetCapabilities();
        if (!Caps.bComputeShaders)
            return true;

        FShaderProgram Program;
        if (!CreateVisualComputeProgram(
                Runner.Factory, Runner.Device, VisualComputeReadOnlyShader,
                "RenderTestVisualComputeReadOnlyProgram", Program))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute read-only buffer fixture program creation failed.");
            return false;
        }

        constexpr uint32_t ElementCount = 64;
        constexpr uint32_t BufferSize = ElementCount * static_cast<uint32_t>(sizeof(float) * 4);
        std::array<float, ElementCount * 4> InputValues{};
        for (uint32_t Index = 0; Index < ElementCount; ++Index)
        {
            InputValues[Index * 4 + 0] = static_cast<float>(Index);
            InputValues[Index * 4 + 1] = static_cast<float>(Index + 10);
            InputValues[Index * 4 + 2] = static_cast<float>(Index + 20);
            InputValues[Index * 4 + 3] = 0.0f;
        }

        FRHIStorageBufferDesc InputDesc;
        InputDesc.Size = BufferSize;
        InputDesc.bHostVisible = true;
        InputDesc.DebugName = "RenderTestVisualReadOnlyInput";
        FRHIStorageBufferDesc OutputDesc;
        OutputDesc.Size = BufferSize;
        OutputDesc.bHostReadable = true;
        OutputDesc.DebugName = "RenderTestVisualReadOnlyOutput";

        FStorageBuffer InputBuffer;
        FStorageBuffer OutputBuffer;
        if (!InputBuffer.Create(Runner.Device, InputDesc, InputValues.data())
            || !OutputBuffer.Create(Runner.Device, OutputDesc))
            return false;

        const FShaderProgramParameter* InputParameter = Program.FindParameter("u_readOnlyInput");
        const FShaderProgramParameter* OutputParameter = Program.FindParameter("u_writeOnlyOutput");
        if (!InputParameter || !OutputParameter)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute read-only program is missing storage buffer reflection.");
            return false;
        }

        bool bDispatchOk = true;
        {
            FComputePass PassObject;
            if (!PassObject.Create(Runner.Device, "RenderTestVisualComputeReadOnlyPass")
                || !PassObject.Begin()
                || !PassObject.BindProgram(Program))
                bDispatchOk = false;
            if (bDispatchOk)
            {
                bDispatchOk = PassObject.BindStorageBuffer(
                        InputParameter->RegisterSpace, InputParameter->BindingIndex,
                        InputBuffer, ERHIAccess::Read)
                    && PassObject.BindStorageBuffer(
                        OutputParameter->RegisterSpace, OutputParameter->BindingIndex,
                        OutputBuffer, ERHIAccess::ReadWrite)
                    && PassObject.Dispatch(1, 1, 1)
                    && PassObject.End();
            }
            // Destroy waits for the dispatch fence before releasing the command
            // list and descriptor sets. Readback below must not race the GPU write.
            PassObject.Destroy();
        }
        if (!bDispatchOk)
            return false;

        std::array<float, ElementCount * 4> OutputValues{};
        if (!OutputBuffer.Readback(0, OutputValues.data(), BufferSize))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute read-only output buffer readback failed.");
            return false;
        }

        bool bOk = true;
        for (uint32_t Index : { 0u, 5u, 63u })
        {
            const float Expected[4] = {
                static_cast<float>(Index) + 1.0f,
                static_cast<float>(Index + 10) + 2.0f,
                static_cast<float>(Index + 20) + 3.0f,
                1.0f
            };
            for (uint32_t Channel = 0; Channel < 4; ++Channel)
            {
                if (std::abs(OutputValues[Index * 4 + Channel] - Expected[Channel]) > 1.0e-4f)
                {
                    TELOS_LOG(LogCore, Error,
                        "[RenderTest/Visual] ComputeReadOnly mismatch at element {} channel {}: got {}, expected {}.",
                        Index, Channel, OutputValues[Index * 4 + Channel], Expected[Channel]);
                    bOk = false;
                }
            }
        }
        return bOk;
    }

    void RunVisualTestsOnRHI(
        FRenderDevice& Device,
        IShaderProgramFactory& Factory,
        IRHIDevice& RHI,
        const TSharedPtr<FVertexBuffer>& StressVertexBuffer,
        const TSharedPtr<FIndexBuffer>& StressIndexBuffer,
        int32_t& OutPassed,
        int32_t& OutFailed)
    {
        FVisualTestRunner Runner(Device, Factory, RHI);
        if (!Runner.Initialize())
        {
            OutPassed = 0;
            OutFailed = 1;
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Visual test setup failed; no visual tests were executed.");
            return;
        }

        TELOS_LOG(LogCore, Verbose, "[TRACE] visual VertexColor begin");
        Runner.Report("VertexColor", RunVisualVertexColorTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual Stress begin");
        Runner.Report("StressVertexColorPassthrough",
            RunVisualStressVertexColorTest(Runner, StressVertexBuffer, StressIndexBuffer));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual Depth begin");
        Runner.Report("Depth", RunVisualDepthTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual Blend begin");
        Runner.Report("Blend", RunVisualBlendTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual Cull begin");
        Runner.Report("Cull", RunVisualCullTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual Material begin");
        Runner.Report("Material", RunVisualMaterialTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual CrossStage begin");
        Runner.Report("CrossStageTexture", RunVisualCrossStageTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual Viewport begin");
        Runner.Report("ViewportAndLoad", RunVisualViewportAndLoadTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual ComputeBuffers begin");
        Runner.Report("ComputeBuffers", RunVisualComputeBuffersTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual ComputeReadOnly begin");
        Runner.Report("ComputeReadOnlyBuffer", RunVisualComputeReadOnlyBufferTest(Runner));
        TELOS_LOG(LogCore, Verbose, "[TRACE] visual suite done");

        OutPassed = Runner.Passed;
        OutFailed = Runner.Failed;
    }
}

RRenderTestEngine::~RRenderTestEngine() = default;

bool RRenderTestEngine::RunVisualTests()
{
    if (FContentStore::Get().IsPackaged())
    {
        TELOS_LOG(LogCore, Info,
            "[RenderTest/Visual] Skipping inline-source visual shader fixtures in packaged mode.");
        return true;
    }

    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* Factory = GetShaderProgramFactory();
    if (!Device || !Device->IsInitialized() || !Factory)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] Visual suite requires an initialized render device and shader factory.");
        return false;
    }

    int32_t Passed = 0;
    int32_t Failed = 0;
    bool bRHICommandExecuted = false;

    const TSharedPtr<FVertexBuffer> StressVertexBuffer = TestVertexBuffer;
    const TSharedPtr<FIndexBuffer> StressIndexBuffer = TestIndexBuffer;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [Device, Factory, StressVertexBuffer, StressIndexBuffer,
            &Passed, &Failed, &bRHICommandExecuted]()
        {
            bRHICommandExecuted = Device->ExecuteRHICommand(
                [Device, Factory, StressVertexBuffer, StressIndexBuffer,
                    &Passed, &Failed](IRHIDevice& RHI)
                {
                    RunVisualTestsOnRHI(
                        *Device, *Factory, RHI, StressVertexBuffer, StressIndexBuffer,
                        Passed, Failed);
                    return true;
                });
        });

    if (!bRenderThreadExecuted || !bRHICommandExecuted)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] Visual suite could not execute on the Render/RHI owner.");
        return false;
    }

    if (Failed > 0)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] Visual suite failed: {} of {} checks failed.",
            Failed, Passed + Failed);
    }
    return Passed > 0 && Failed == 0;
}

void RRenderTestEngine::Init()
{
    RDefaultEngine::Init();
    TELOS_LOG(LogCore, Verbose, "[TRACE] init: RDefaultEngine::Init done");

    if (ShowLightingCubeScene)
    {
        if (!InitializeLightingCubeScene())
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to initialize the isolated lighting-cube scene.");
            RequestExit(1);
            return;
        }

        if (!InitializeSurfaceSmokeTest())
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to initialize the Surface content smoke test.");
            RequestExit(1);
        }
        return;
    }

    RWorld* World = GetWorld();
    FRenderDevice* Device = GetRenderDevice();
    if (!World || !Device || !InitializeTestAssets()
        || !CreateRenderTestScene(
            *World, *ReferenceMesh, *ReferenceVertexColorMaterial,
            !SingleMeshTriangleBenchmark))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Failed to load authored assets or create the render-test reference scene.");
        RequestExit(1);
        return;
    }

    if (!InitializeSurfaceSmokeTest())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Failed to initialize the Surface content smoke test.");
        RequestExit(1);
        return;
    }

    TELOS_LOG(LogCore, Verbose, "[TRACE] init: scene created");
    if (!InitializeRenderTests())
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Render test initialization failed.");
        RequestExit(1);
        return;
    }
    TELOS_LOG(LogCore, Verbose, "[TRACE] init: InitializeRenderTests done");

    if (!SingleMeshTriangleBenchmark)
    {
        // Visual assertions report failures but do not prevent the test scene from
        // remaining visible for inspection.
        TELOS_LOG(LogCore, Verbose, "[TRACE] init: RunVisualTests");
        RunVisualTests();
        TELOS_LOG(LogCore, Verbose, "[TRACE] init: RunVisualTests done");
    }
    else
    {
        TELOS_LOG(LogCore, Info,
            "[RenderTest] Single-mesh benchmark active; visual/resource stress suites are disabled.");
    }
    bRenderTestsInitialized = true;
}

bool RRenderTestEngine::InitializeSurfaceSmokeTest()
{
    if (!ValidateSurfaceCoordinateSpace())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Physical/logical coordinate conversion returned an invalid result.");
        return false;
    }

    if (!ValidateSurfacePointerRouting())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Pointer density conversion, enter/leave, or capture/focus routing failed.");
        return false;
    }

    if (!ValidateSurfaceInputRouterReentrancy())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Re-entrant input-target focus changes did not preserve the latest focus request.");
        return false;
    }

    if (!ValidateSurfaceViewportManagerReentrancy())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Viewport registration or resize callbacks corrupted manager membership.");
        return false;
    }

    FSurfaceApplication& Application = FSurfaceApplication::Get();
    const TArray<TSharedRef<SurfaceWindow>>& Windows = Application.GetWindows();
    if (Windows.IsEmpty())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] No Surface window is available for the content test.");
        return false;
    }

    // Exercise the new runtime window controls without changing the user's
    // lasting window configuration. Size and position are requested at their
    // existing values; resizability is toggled and restored synchronously.
    SurfaceWindow* MainWindow = Windows[0].Get();
    const FString OriginalTitle = MainWindow->GetTitle();
    const FVector2D OriginalClientSize = MainWindow->GetClientSize();
    FIntPoint OriginalPosition;
    const bool bPositionQuerySupported = MainWindow->GetPosition(OriginalPosition);
    const bool bOriginalResizable = MainWindow->GetDefinition().bResizable;
    const bool bWasFullscreen = MainWindow->IsFullscreen();
    MainWindow->SetTitle(FString("TelosEngine Surface window API probe"));
    const bool bTitleMutationValid =
        MainWindow->GetTitle() == FString("TelosEngine Surface window API probe");
    MainWindow->SetTitle(OriginalTitle);
    const bool bWindowSizeRequestValid =
        MainWindow->SetClientSize(OriginalClientSize);
    const bool bWindowPositionRequestValid =
        !bPositionQuerySupported || MainWindow->SetPosition(OriginalPosition);
    const bool bResizableChangeValid = bWasFullscreen
        || MainWindow->SetResizable(!bOriginalResizable);
    const bool bResizableRestoreValid = bWasFullscreen
        || MainWindow->SetResizable(bOriginalResizable);
    if (!bTitleMutationValid || !bWindowSizeRequestValid
        || !bWindowPositionRequestValid || !bResizableChangeValid
        || !bResizableRestoreValid)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Runtime window-management contract failed "
            "(title={}, size={}, position={}, resizable-change={}, resizable-restore={}).",
            bTitleMutationValid, bWindowSizeRequestValid,
            bWindowPositionRequestValid, bResizableChangeValid,
            bResizableRestoreValid);
        return false;
    }

    if (!ValidateSurfaceWindowLifecycleNotifications(*MainWindow))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Native window lifecycle notification routing failed.");
        return false;
    }

    ISurfaceContext* Context = Windows[0]->GetSurfaceContext();
    if (!Context)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] The main window has no SurfaceCore content context.");
        return false;
    }

    ISurfaceDocument* Document =
        Context->LoadDocument(FString("/Project/UI/SurfaceSmokeTest.xml"));
    if (!Document || !Document->IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not load /Project/UI/SurfaceSmokeTest.xml.");
        return false;
    }

    Document->Show();
    if (!Document->IsVisible())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] The Surface smoke-test document did not become visible.");
        return false;
    }

    if (!ValidateSurfaceCorePointerInteraction(*Context, *Document))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Native touch/pen interaction regression test failed.");
        return false;
    }

    // Exercise the backend-neutral DOM contract without changing the visible composition.
    ISurfaceElement* Panel = Document->GetElementById(FString("surface-panel"));
    ISurfaceElement* Probe = Document->CreateElement(FString("div"));
    if (!Panel || !Probe)
        return false;

    const FSurfaceElementHandle ProbeHandle = Probe->GetHandle();
    if (!ProbeHandle.IsValid() || ProbeHandle.Get() != Probe)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] A live element did not produce a valid weak handle.");
        return false;
    }

    // Focus loss must release every key held by the content context, even
    // though the focused DOM element itself remains focused for reactivation.
    ISurfaceElement* InputProbe = Document->CreateElement(FString("input"));
    if (!InputProbe)
        return false;
    InputProbe->SetAttribute(FString("type"), FString("text"));
    InputProbe->SetAttribute(
        FString("style"),
        FString("position: absolute; left: -1000px; top: -1000px; width: 1px; height: 1px;"));
    if (!Panel->AppendChild(*InputProbe) || !InputProbe->Focus(false))
    {
        if (InputProbe->IsValid())
            Panel->RemoveChild(*InputProbe);
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not focus the transient input-state probe.");
        return false;
    }

    int32_t KeyDownCount = 0;
    int32_t KeyUpCount = 0;
    int32_t TextInputCount = 0;
    bool bInitialKeyMetadataValid = false;
    bool bRepeatMetadataValid = false;
    bool bKeyUpMetadataValid = false;
    bool bSyntheticKeyUpMetadataValid = false;
    bool bTextMetadataValid = false;
    const ESurfaceInputModifier ExpectedKeyModifiers =
        ESurfaceInputModifier::Control | ESurfaceInputModifier::Shift;
    const FSurfaceEventSubscriptionId KeyDownSubscription = Panel->AddEventListener(
        FString("keydown"),
        [&](FSurfaceEvent& Event)
        {
            if (Event.TargetElement != InputProbe)
                return;
            ++KeyDownCount;
            if (!Event.bHasKeyboardData)
                return;
            const bool bExpectedKey = Event.Keyboard.Key == ESurfaceKey::A
                && Event.Keyboard.PhysicalKey == ESurfaceKey::E
                && Event.Keyboard.Modifiers == ExpectedKeyModifiers;
            if (bExpectedKey && !Event.Keyboard.bRepeat)
                bInitialKeyMetadataValid = true;
            else if (bExpectedKey && Event.Keyboard.bRepeat)
                bRepeatMetadataValid = true;
        }, true);
    const FSurfaceEventSubscriptionId KeyUpSubscription = Panel->AddEventListener(
        FString("keyup"),
        [&](FSurfaceEvent& Event)
        {
            if (Event.TargetElement != InputProbe)
                return;
            ++KeyUpCount;
            if (Event.bHasKeyboardData
                && Event.Keyboard.Key == ESurfaceKey::A
                && Event.Keyboard.PhysicalKey == ESurfaceKey::E
                && Event.Keyboard.Modifiers == ExpectedKeyModifiers
                && !Event.Keyboard.bRepeat)
            {
                bKeyUpMetadataValid = true;
            }
            if (Event.bHasKeyboardData
                && Event.Keyboard.Key == ESurfaceKey::B
                && Event.Keyboard.PhysicalKey == ESurfaceKey::E
                && Event.Keyboard.Modifiers == ESurfaceInputModifier::None
                && !Event.Keyboard.bRepeat)
            {
                bSyntheticKeyUpMetadataValid = true;
            }
        }, true);
    const FSurfaceEventSubscriptionId TextInputSubscription = Panel->AddEventListener(
        FString("textinput"),
        [&](FSurfaceEvent& Event)
        {
            if (Event.TargetElement != InputProbe)
                return;
            ++TextInputCount;
            bTextMetadataValid = Event.bHasKeyboardData
                && Event.Keyboard.Text == FString("Surface text");
        }, true);
    if (KeyDownSubscription == InvalidSurfaceEventSubscriptionId
        || KeyUpSubscription == InvalidSurfaceEventSubscriptionId
        || TextInputSubscription == InvalidSurfaceEventSubscriptionId)
    {
        if (KeyDownSubscription != InvalidSurfaceEventSubscriptionId)
            Panel->RemoveEventListener(KeyDownSubscription);
        if (KeyUpSubscription != InvalidSurfaceEventSubscriptionId)
            Panel->RemoveEventListener(KeyUpSubscription);
        if (TextInputSubscription != InvalidSurfaceEventSubscriptionId)
            Panel->RemoveEventListener(TextInputSubscription);
        Panel->RemoveChild(*InputProbe);
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not attach transient keyboard/text event probes.");
        return false;
    }

    FSurfaceInputEvent ProbeKeyDown;
    ProbeKeyDown.Type = ESurfaceInputEventType::KeyDown;
    ProbeKeyDown.Key = ESurfaceKey::A;
    ProbeKeyDown.PhysicalKey = ESurfaceKey::E;
    ProbeKeyDown.Modifiers = ExpectedKeyModifiers;
    Context->ProcessInputEvent(ProbeKeyDown);

    // Repeated native key-down events must continue reaching focused controls
    // and retain the platform repeat flag and physical/logical key identities.
    FSurfaceInputEvent ProbeKeyRepeat = ProbeKeyDown;
    ProbeKeyRepeat.bRepeat = true;
    Context->ProcessInputEvent(ProbeKeyRepeat);

    // Exercise preedit update, commit, and cancellation through the same
    // Surface event path used by the native IME.
    FSurfaceInputEvent ProbeImePreedit;
    ProbeImePreedit.Type = ESurfaceInputEventType::TextEditing;
    ProbeImePreedit.Text = FString("候補");
    ProbeImePreedit.TextStart = 1;
    ProbeImePreedit.TextLength = 1;
    const bool bImePreeditProcessed = Context->ProcessInputEvent(ProbeImePreedit);

    FSurfaceInputEvent ProbeImeCommit;
    ProbeImeCommit.Type = ESurfaceInputEventType::TextInput;
    ProbeImeCommit.Text = FString("かな");
    const bool bImeCommitProcessed = Context->ProcessInputEvent(ProbeImeCommit);

    FSurfaceInputEvent ProbeImeCancelPreedit = ProbeImePreedit;
    ProbeImeCancelPreedit.Text = FString("кандидат");
    ProbeImeCancelPreedit.TextStart = 0;
    ProbeImeCancelPreedit.TextLength = 3;
    const bool bImeCancelPreeditProcessed =
        Context->ProcessInputEvent(ProbeImeCancelPreedit);
    FSurfaceInputEvent ProbeImeCancel;
    ProbeImeCancel.Type = ESurfaceInputEventType::TextEditing;
    const bool bImeCancelProcessed = Context->ProcessInputEvent(ProbeImeCancel);

    FSurfaceInputEvent ProbeTextInput;
    ProbeTextInput.Type = ESurfaceInputEventType::TextInput;
    ProbeTextInput.Text = FString("Surface text");
    Context->ProcessInputEvent(ProbeTextInput);

    FSurfaceInputEvent ProbeKeyUp;
    ProbeKeyUp.Type = ESurfaceInputEventType::KeyUp;
    ProbeKeyUp.Key = ESurfaceKey::A;
    ProbeKeyUp.PhysicalKey = ESurfaceKey::E;
    ProbeKeyUp.Modifiers = ExpectedKeyModifiers;
    Context->ProcessInputEvent(ProbeKeyUp);

    FSurfaceInputEvent ProbeFocusLost;
    ProbeFocusLost.Type = ESurfaceInputEventType::FocusChanged;
    ProbeFocusLost.bFocused = false;
    FSurfaceInputEvent ProbeSecondKeyDown;
    ProbeSecondKeyDown.Type = ESurfaceInputEventType::KeyDown;
    ProbeSecondKeyDown.Key = ESurfaceKey::B;
    ProbeSecondKeyDown.PhysicalKey = ESurfaceKey::E;
    Context->ProcessInputEvent(ProbeSecondKeyDown);
    Context->ProcessInputEvent(ProbeFocusLost);

    const bool bWindowFocusReleasedKey =
        KeyDownCount == 3 && KeyUpCount == 2;
    Context->ProcessInputEvent(ProbeSecondKeyDown);
    Context->ClearKeyboardFocus();
    const bool bTargetFocusReleasedKey =
        KeyDownCount == 4 && KeyUpCount == 3;

    // Clipboard operations are performed by RmlUi's text-input widget through
    // SurfaceCore's system interface and the active Surface platform service.
    const FString PreviousClipboard = FApplication::Get().GetClipboardText();
    InputProbe->SetAttribute(FString("value"), FString("Surface clipboard seed"));
    bool bClipboardValid = InputProbe->Focus(false);
    const auto SendClipboardShortcut = [&Context](ESurfaceKey Key, bool bDown)
    {
        FSurfaceInputEvent Event;
        Event.Type = bDown
            ? ESurfaceInputEventType::KeyDown
            : ESurfaceInputEventType::KeyUp;
        Event.Key = Key;
        Event.Modifiers = ESurfaceInputModifier::Control;
        return Context->ProcessInputEvent(Event);
    };
    if (bClipboardValid)
    {
        SendClipboardShortcut(ESurfaceKey::A, true);
        SendClipboardShortcut(ESurfaceKey::A, false);
        SendClipboardShortcut(ESurfaceKey::C, true);
        SendClipboardShortcut(ESurfaceKey::C, false);
        const FString CopiedText = FApplication::Get().GetClipboardText();
        const bool bClipboardCopyValid =
            CopiedText == FString("Surface clipboard seed");

        FApplication::Get().SetClipboardText(FString("Surface paste seed"));
        SendClipboardShortcut(ESurfaceKey::A, true);
        SendClipboardShortcut(ESurfaceKey::A, false);
        SendClipboardShortcut(ESurfaceKey::V, true);
        SendClipboardShortcut(ESurfaceKey::V, false);
        const bool bClipboardPasteValid =
            InputProbe->GetAttribute(FString("value")) == FString("Surface paste seed");

        SendClipboardShortcut(ESurfaceKey::A, true);
        SendClipboardShortcut(ESurfaceKey::A, false);
        SendClipboardShortcut(ESurfaceKey::X, true);
        SendClipboardShortcut(ESurfaceKey::X, false);
        const bool bClipboardCutValid =
            InputProbe->GetAttribute(FString("value")).IsEmpty()
            && FApplication::Get().GetClipboardText() == FString("Surface paste seed");
        bClipboardValid = bClipboardCopyValid
            && bClipboardPasteValid && bClipboardCutValid;
    }

    // Restore the host clipboard even when the Surface shortcut path fails.
    FApplication::Get().SetClipboardText(PreviousClipboard);
    Context->ClearKeyboardFocus();

    Panel->RemoveEventListener(KeyDownSubscription);
    Panel->RemoveEventListener(KeyUpSubscription);
    Panel->RemoveEventListener(TextInputSubscription);
    Panel->RemoveChild(*InputProbe);
    const bool bKeyboardTextValid = bInitialKeyMetadataValid
        && bRepeatMetadataValid && bKeyUpMetadataValid
        && bSyntheticKeyUpMetadataValid
        && TextInputCount == 1 && bTextMetadataValid;
    const bool bImeValid = bImePreeditProcessed && bImeCommitProcessed
        && bImeCancelPreeditProcessed && bImeCancelProcessed;
    if (!bWindowFocusReleasedKey || !bTargetFocusReleasedKey
        || !bKeyboardTextValid || !bImeValid || !bClipboardValid)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Keyboard/text input regression failed "
            "(window-focus-release={}, target-focus-release={}, key-metadata={}, "
            "repeat={}, key-up-metadata={}, synthetic-key-up={}, text={}, "
            "IME-preedit={}, IME-commit={}, IME-cancel-preedit={}, IME-cancel={}, "
            "clipboard={}, key-down={}, key-up={}, text-input={}).",
            bWindowFocusReleasedKey, bTargetFocusReleasedKey,
            bInitialKeyMetadataValid, bRepeatMetadataValid, bKeyUpMetadataValid,
            bSyntheticKeyUpMetadataValid, bKeyboardTextValid,
            bImePreeditProcessed, bImeCommitProcessed,
            bImeCancelPreeditProcessed, bImeCancelProcessed, bClipboardValid,
            KeyDownCount, KeyUpCount, TextInputCount);
        return false;
    }

    // Tab navigation must advance and reverse within the document, and keyboard
    // focus must request the :focus-visible state on the destination controls.
    ISurfaceElement* FirstTabButton =
        Document->GetElementById(FString("surface-tab-markup-probe"));
    ISurfaceElement* SecondTabButton = Document->CreateElement(FString("button"));
    if (!FirstTabButton || !SecondTabButton)
        return false;

    // The first control gets its tab order from XML translation. The second
    // receives the same semantics through the runtime DOM attribute setter.
    SecondTabButton->SetAttribute(FString("type"), FString("button"));
    SecondTabButton->SetAttribute(FString("tabindex"), FString("0"));
    const bool bTabButtonsConfigured =
        SecondTabButton->SetStyleProperty(FString("position"), FString("absolute"))
        && SecondTabButton->SetStyleProperty(FString("left"), FString("-960px"))
        && SecondTabButton->SetStyleProperty(FString("top"), FString("-1000px"))
        && SecondTabButton->SetStyleProperty(FString("width"), FString("24px"))
        && SecondTabButton->SetStyleProperty(FString("height"), FString("24px"))
        && Panel->AppendChild(*SecondTabButton)
        && Context->Update();
    int32_t FirstFocusCount = 0;
    int32_t SecondFocusCount = 0;
    bool bFirstFocusVisible = false;
    bool bSecondFocusVisible = false;
    const FSurfaceEventSubscriptionId FirstFocusSubscription =
        FirstTabButton->AddEventListener(FString("focus"),
            [&](FSurfaceEvent& Event)
            {
                ++FirstFocusCount;
                bFirstFocusVisible = Event.bFocusVisible;
            });
    const FSurfaceEventSubscriptionId SecondFocusSubscription =
        SecondTabButton->AddEventListener(FString("focus"),
            [&](FSurfaceEvent& Event)
            {
                ++SecondFocusCount;
                bSecondFocusVisible = Event.bFocusVisible;
            });
    if (FirstFocusSubscription == InvalidSurfaceEventSubscriptionId
        || SecondFocusSubscription == InvalidSurfaceEventSubscriptionId)
    {
        if (FirstFocusSubscription != InvalidSurfaceEventSubscriptionId)
            FirstTabButton->RemoveEventListener(FirstFocusSubscription);
        if (SecondFocusSubscription != InvalidSurfaceEventSubscriptionId)
            SecondTabButton->RemoveEventListener(SecondFocusSubscription);
        if (FirstTabButton->IsValid())
            Panel->RemoveChild(*FirstTabButton);
        if (SecondTabButton->IsValid())
            Panel->RemoveChild(*SecondTabButton);
        return false;
    }

    const bool bInitialTabFocus = bTabButtonsConfigured
        && FirstTabButton->Focus(true);
    FSurfaceInputEvent TabForward;
    TabForward.Type = ESurfaceInputEventType::KeyDown;
    TabForward.Key = ESurfaceKey::Tab;
    Context->ProcessInputEvent(TabForward);
    const bool bTabAdvanced = SecondFocusCount == 1 && bSecondFocusVisible;

    FSurfaceInputEvent TabBackward = TabForward;
    TabBackward.Modifiers = ESurfaceInputModifier::Shift;
    Context->ProcessInputEvent(TabBackward);
    const bool bShiftTabReturned = FirstFocusCount >= 2 && bFirstFocusVisible;

    FirstTabButton->RemoveEventListener(FirstFocusSubscription);
    SecondTabButton->RemoveEventListener(SecondFocusSubscription);
    Context->ClearKeyboardFocus();
    if (FirstTabButton->IsValid())
        Panel->RemoveChild(*FirstTabButton);
    if (SecondTabButton->IsValid())
        Panel->RemoveChild(*SecondTabButton);
    if (!bInitialTabFocus || !bTabAdvanced || !bShiftTabReturned)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Tab/focus-visible regression failed "
            "(initial-focus={}, forward={}, reverse={}, first-focus-count={}, "
            "second-focus-count={}, first-visible={}, second-visible={}).",
            bInitialTabFocus, bTabAdvanced, bShiftTabReturned,
            FirstFocusCount, SecondFocusCount,
            bFirstFocusVisible, bSecondFocusVisible);
        return false;
    }

    Probe->SetAttribute(FString("id"), FString("surface-contract-probe"));
    Probe->SetAttribute(FString("style"), FString("display: none;"));
    Probe->SetTextContent(FString("Surface DOM contract"));
    ISurfaceElement* LayoutProbe = Document->CreateElement(FString("div"));
    if (!LayoutProbe
        || !LayoutProbe->SetStyleProperty(FString("position"), FString("absolute"))
        || !LayoutProbe->SetStyleProperty(FString("left"), FString("12px"))
        || !LayoutProbe->SetStyleProperty(FString("top"), FString("14px"))
        || !LayoutProbe->SetStyleProperty(FString("width"), FString("120px"))
        || !LayoutProbe->SetStyleProperty(FString("height"), FString("60px"))
        || !Panel->AppendChild(*LayoutProbe)
        || !Context->Update())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not create or update the transient element layout probe.");
        return false;
    }

    const FSurfaceElementLayout Layout = LayoutProbe->GetLayout();
    if (!Layout.bHasLayout || !Layout.bVisible
        || Layout.BorderSize.X <= 0.0f || Layout.BorderSize.Y <= 0.0f
        || Layout.ClientSize.X <= 0.0f || Layout.ClientSize.Y <= 0.0f
        || !LayoutProbe->IsPointInside(
            FVector2f(Layout.AbsolutePosition.X + 1.0f, Layout.AbsolutePosition.Y + 1.0f)))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Surface element layout, visibility or hit-test data was invalid.");
        return false;
    }
    Panel->RemoveChild(*LayoutProbe);
    if (LayoutProbe->IsValid())
        return false;

    if (!Panel->AppendChild(*Probe)
        || Document->GetElementById(FString("surface-contract-probe")) != Probe
        || Probe->GetParentElement() != Panel
        || Probe->GetTextContent() != FString("Surface DOM contract"))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Surface element creation, attachment or text-content validation failed.");
        return false;
    }

    ISurfaceElement* Prefix = Document->CreateTextNode(FString("Prefix: "));
    if (!Prefix || !Probe->InsertChild(*Prefix, 0)
        || Probe->GetTextContent() != FString("Prefix: Surface DOM contract")
        || !Probe->InsertChild(*Prefix, 1)
        || Probe->GetTextContent() != FString("Surface DOM contractPrefix: "))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Surface text-node insertion or reordering validation failed.");
        return false;
    }

    const FSurfaceEventSubscriptionId Subscription = Probe->AddEventListener(
        FString("click"),
        [](FSurfaceEvent&) {});
    if (Subscription == InvalidSurfaceEventSubscriptionId
        || !Probe->RemoveEventListener(Subscription))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Surface event subscription removal validation failed.");
        return false;
    }

    std::shared_ptr<int> CapturedState = std::make_shared<int>(1);
    std::weak_ptr<int> WeakCapturedState = CapturedState;
    const FSurfaceEventSubscriptionId DetachSubscription = Probe->AddEventListener(
        FString("change"),
        [CapturedState](FSurfaceEvent&) {});
    CapturedState.reset();
    if (DetachSubscription == InvalidSurfaceEventSubscriptionId)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Surface event subscription attachment validation failed.");
        return false;
    }

    if (!Panel->RemoveChild(*Probe) || Probe->IsValid()
        || ProbeHandle.IsValid() || ProbeHandle.Get() != nullptr
        || !WeakCapturedState.expired())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Surface element removal did not invalidate its handles and release event state.");
        return false;
    }

    // The weak-handle contract also covers whole-document close and whole-context
    // destruction. These must detach callbacks before their native elements disappear.
    ISurfaceDocument* CloseProbeDocument = Context->LoadDocumentFromMemory(
        FString("<surface><body><div id=\"document-close-probe\" /></body></surface>"),
        FString("[Surface document-close lifetime probe]"));
    ISurfaceElement* CloseProbeElement = CloseProbeDocument
        ? CloseProbeDocument->GetElementById(FString("document-close-probe"))
        : nullptr;
    if (!CloseProbeDocument || !CloseProbeDocument->IsValid() || !CloseProbeElement)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not create the document-close lifetime probe.");
        return false;
    }

    const FSurfaceElementHandle CloseProbeHandle = CloseProbeElement->GetHandle();
    std::shared_ptr<int> CloseCapturedState = std::make_shared<int>(1);
    std::weak_ptr<int> WeakCloseCapturedState = CloseCapturedState;
    const FSurfaceEventSubscriptionId CloseProbeSubscription = CloseProbeElement->AddEventListener(
        FString("change"),
        [CloseCapturedState](FSurfaceEvent&) {});
    CloseCapturedState.reset();
    if (!CloseProbeHandle.IsValid()
        || CloseProbeSubscription == InvalidSurfaceEventSubscriptionId)
    {
        CloseProbeDocument->Close();
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not attach the document-close lifetime probe.");
        return false;
    }

    CloseProbeDocument->Close();
    const bool bDocumentCloseInvalidated =
        !CloseProbeDocument->IsValid()
        && CloseProbeDocument->GetElementById(FString("document-close-probe")) == nullptr
        && !CloseProbeHandle.IsValid()
        && CloseProbeHandle.Get() == nullptr
        && WeakCloseCapturedState.expired();
    if (!bDocumentCloseInvalidated)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Closing a document did not invalidate its element handles and release event state.");
        return false;
    }

    FSurfaceRuntime* Runtime = FSurfaceApplication::Get().GetSurfaceRuntime();
    FSurfaceContextDesc LifetimeContextDesc;
    LifetimeContextDesc.Name = FString("SurfaceLifetimeProbeContext");
    LifetimeContextDesc.CoordinateSpace = Context->GetCoordinateSpace();
    ISurfaceContext* LifetimeContext =
        Runtime ? Runtime->CreateContext(LifetimeContextDesc) : nullptr;
    if (!LifetimeContext)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not create the context-destruction lifetime probe.");
        return false;
    }

    ISurfaceDocument* ContextProbeDocument = LifetimeContext->LoadDocumentFromMemory(
        FString("<surface><body><div id=\"context-destroy-probe\" /></body></surface>"),
        FString("[Surface context-destroy lifetime probe]"));
    ISurfaceElement* ContextProbeElement = ContextProbeDocument
        ? ContextProbeDocument->GetElementById(FString("context-destroy-probe"))
        : nullptr;
    if (!ContextProbeDocument || !ContextProbeDocument->IsValid() || !ContextProbeElement)
    {
        Runtime->DestroyContext(*LifetimeContext);
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not create the context-destruction document probe.");
        return false;
    }

    const FSurfaceElementHandle ContextProbeHandle = ContextProbeElement->GetHandle();
    std::shared_ptr<int> ContextCapturedState = std::make_shared<int>(1);
    std::weak_ptr<int> WeakContextCapturedState = ContextCapturedState;
    const FSurfaceEventSubscriptionId ContextProbeSubscription =
        ContextProbeElement->AddEventListener(
            FString("change"),
            [ContextCapturedState](FSurfaceEvent&) {});
    ContextCapturedState.reset();
    if (!ContextProbeHandle.IsValid()
        || ContextProbeSubscription == InvalidSurfaceEventSubscriptionId)
    {
        Runtime->DestroyContext(*LifetimeContext);
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Could not attach the context-destruction lifetime probe.");
        return false;
    }

    const bool bContextDestroyed = Runtime->DestroyContext(*LifetimeContext);
    const bool bContextDestroyInvalidated =
        bContextDestroyed
        && !ContextProbeHandle.IsValid()
        && ContextProbeHandle.Get() == nullptr
        && WeakContextCapturedState.expired();
    if (!bContextDestroyInvalidated)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Surface] Destroying a context did not invalidate its element handles and release event state (destroyed={}, handle-valid={}, callback-retained={}).",
            bContextDestroyed, ContextProbeHandle.IsValid(), !WeakContextCapturedState.expired());
        return false;
    }

    TELOS_LOG(LogCore, Info,
        "[RenderTest/Surface] Loaded the project UI document. "
        "Move the pointer over the right-hand tile to exercise Surface input routing.");
    return true;
}

bool RRenderTestEngine::InitializeLightingCubeScene()
{
    RWorld* PreviousWorld = GetWorld();
    FSceneViewportManager* ViewportManager = GetSceneViewportManager();
    if (!PreviousWorld || !ViewportManager || !GetGameInstance())
        return false;

    FString AssetError;
    if (!InitializeRenderTestLightingAssets(LightingCubeMaterial, &AssetError)
        || !LightingCubeMaterial.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/LightingCube] Failed to load the lighting material: {}",
            AssetError.CStr());
        return false;
    }

    // Use a separate World and Renderer Scene so this fixture never shares actors,
    // lights, primitives or scene revisions with the benchmark/stress-test World.
    RWorld* LightingWorld = CreateWorld(EWorldContextType::Game, GetGameInstance());
    if (!LightingWorld)
        return false;

    if (!SetActiveWorld(LightingWorld))
    {
        DestroyWorld(LightingWorld);
        return false;
    }

    // The default engine created the main viewport before the project-specific
    // fixture was selected. Rebind it to the new World before retiring the old one.
    for (const TSharedRef<FSceneViewport>& Viewport : ViewportManager->GetViewports())
        Viewport->SetWorld(LightingWorld);

    if (!DestroyWorld(PreviousWorld))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/LightingCube] Could not retire the default empty World.");
        return false;
    }

    if (!CreateRenderTestLightingCubeScene(
            *LightingWorld, *LightingCubeMaterial.Get()))
        return false;

    TELOS_LOG(LogCore, Info,
        "[RenderTest/LightingCube] Active isolated lighting scene; benchmark and stress fixtures are disabled.");
    return true;
}

bool RRenderTestEngine::InitializeTestAssets()
{
    FRenderTestAssets Assets;
    FString Error;
    if (!InitializeRenderTestAssets(UniformAllocatorStress, Assets, &Error))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Assets] Could not initialize project assets: {}",
            Error.CStr());
        return false;
    }

    ReferenceMesh = eastl::move(Assets.ReferenceMesh);
    ReferenceVertexColorMaterial =
        eastl::move(Assets.ReferenceVertexColorMaterial);
    StressMesh = eastl::move(Assets.StressMesh);
    VertexReplacementMesh = eastl::move(Assets.VertexReplacementMesh);
    IndexReplacementMesh = eastl::move(Assets.IndexReplacementMesh);
    NeutralTextureAsset = eastl::move(Assets.NeutralTexture);
    AccentTextureAsset = eastl::move(Assets.AccentTexture);
    SceneMaterial = eastl::move(Assets.SceneMaterial);
    TextureReplacementMaterial = eastl::move(Assets.TextureReplacementMaterial);
    ShaderReplacementMaterial = eastl::move(Assets.ShaderReplacementMaterial);
    return ReferenceMesh.IsValid() && StressMesh.IsValid()
        && VertexReplacementMesh.IsValid() && IndexReplacementMesh.IsValid()
        && NeutralTextureAsset.IsValid() && AccentTextureAsset.IsValid()
        && ReferenceVertexColorMaterial.IsValid()
        && SceneMaterial.IsValid() && TextureReplacementMaterial.IsValid()
        && ShaderReplacementMaterial.IsValid();
}

bool RRenderTestEngine::InitializeRenderTests()
{
    if (!ValidateTransformMath())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Core transform-to-matrix invariants failed.");
        return false;
    }

    if (!GetRenderDevice() || !GetRenderDevice()->IsInitialized()
        || !GetShaderProgramFactory() || !GetWorld())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] The engine, render device, shader factory or active world is unavailable.");
        return false;
    }

    if (SingleMeshTriangleBenchmark)
        return CreateSingleMeshTriangleBenchmark();

    if (!InitializeGraphicsResources())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Graphics resource setup failed; primitive creation was not attempted.");
        return false;
    }

    if (!CreatePrimitiveGrid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Primitive-grid creation failed after {} of {} primitives.",
            TestPrimitives.Num(), TestPrimitiveCount);
        return false;
    }
    if (!InitializeOffscreenViewports())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Standalone scene viewport creation failed.");
        return false;
    }
    TELOS_LOG(LogCore, Verbose, "[TRACE] init: graphics resources + grid done");
    if (!InitializeComputeTest())
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Compute test setup/execution failed; graphics stress tests will continue.");
    TELOS_LOG(LogCore, Verbose, "[TRACE] init: compute test done");
    RunCopyQueueTest();
    TELOS_LOG(LogCore, Verbose, "[TRACE] init: copy queue test done");
    return true;
}

bool RRenderTestEngine::RunShaderValidationTests()
{
    if (FContentStore::Get().IsPackaged())
    {
        TELOS_LOG(LogCore, Info,
            "[RenderTest/ShaderValidation] Skipping inline-source shader validation tests in packaged mode.");
        return true;
    }

    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* Factory = GetShaderProgramFactory();
    if (!Device || !Factory)
        return false;

    constexpr const char* VertexSource = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput Input)
        {
            VertexOutput Output;
            Output.Position = float4(Input.Position, 1.0);
            Output.Color = float4(0.2, 0.7, 1.0, 1.0);
            return Output;
        }
    )";

    constexpr const char* MatchingFragmentSource = R"(
        struct PixelInput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput Input) : SV_Target0
        {
            return Input.Color + Input.Position * 0.00000001;
        }
    )";

    constexpr const char* MissingPositionFragmentSource = R"(
        struct PixelInput
        {
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput Input) : SV_Target0
        {
            return Input.Color;
        }
    )";

    const auto MakeSource = [VertexSource](const char* FragmentSource, const char* DebugName)
    {
        FShaderProgramSourceDesc Source;
        Source.VertexSource = VertexSource;
        Source.FragmentSource = FragmentSource;
        Source.VertexEntryPoint = "VSMain";
        Source.FragmentEntryPoint = "PSMain";
        Source.DebugName = DebugName;
        return Source;
    };

    FShaderProgram ValidProgram;
    const FShaderProgramSourceDesc ValidSource =
        MakeSource(MatchingFragmentSource, "RenderTestShaderValidationBaseline");
    if (!Factory->CreateProgram(*Device, ValidSource, ValidProgram)
        || !ValidProgram.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/ShaderValidation] Valid baseline shader program was rejected.");
        ValidProgram.Destroy();
        return false;
    }
    ValidProgram.Destroy();
    TELOS_LOG(LogCore, Info,
        "[RenderTest/ShaderValidation] Matching vertex/pixel signatures accepted.");

    constexpr const char* SampledTextureFragmentSource = R"(
        struct PixelInput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        Texture2D<float4> u_testTexture;
        SamplerState u_testSampler;

        [shader("fragment")]
        float4 PSMain(PixelInput Input) : SV_Target0
        {
            return u_testTexture.Sample(
                u_testSampler, float2(0.5, 0.5)) * Input.Color;
        }
    )";

    FShaderProgram SampledTextureProgram;
    const FShaderProgramSourceDesc SampledTextureSource =
        MakeSource(SampledTextureFragmentSource, "RenderTestTextureResourceReflection");
    if (!Factory->CreateProgram(*Device, SampledTextureSource, SampledTextureProgram)
        || !SampledTextureProgram.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/ShaderValidation] A valid Texture2D/SamplerState shader was rejected.");
        SampledTextureProgram.Destroy();
        return false;
    }

    const FShaderProgramParameter* TextureParameter =
        SampledTextureProgram.FindParameter("u_testTexture");
    const FShaderProgramParameter* SamplerParameter =
        SampledTextureProgram.FindParameter("u_testSampler");
    const FShaderUniform* TextureBinding =
        SampledTextureProgram.FindTextureBinding("u_testTexture");
    const bool bTextureReflectionValid =
        TextureParameter
        && TextureParameter->Kind == ERenderShaderParameterKind::Texture
        && TextureParameter->Dimension == ERenderShaderResourceDimension::Texture2D
        && SamplerParameter
        && SamplerParameter->Kind == ERenderShaderParameterKind::Sampler
        && SamplerParameter->BindingSlot == TextureParameter->BindingSlot
        && TextureBinding && TextureBinding->IsValid();
    SampledTextureProgram.Destroy();
    if (!bTextureReflectionValid)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/ShaderValidation] Texture2D reflection did not expose a valid texture/sampler binding pair.");
        return false;
    }
    TELOS_LOG(LogCore, Info,
        "[RenderTest/ShaderValidation] Texture2D dimensions and sampler pairing reflected correctly.");

    const ERenderGraphicsAPI GraphicsAPI = Device->GetGraphicsAPI();
    if (GraphicsAPI == ERenderGraphicsAPI::Direct3D11
        || GraphicsAPI == ERenderGraphicsAPI::Direct3D12)
    {
        FShaderProgram InvalidProgram;
        const FShaderProgramSourceDesc InvalidSource =
            MakeSource(MissingPositionFragmentSource,
                "RenderTestMissingSVPositionRegression");
        const bool bCreated = Factory->CreateProgram(*Device, InvalidSource, InvalidProgram);
        const bool bRejected = !bCreated && !InvalidProgram.IsValid();
        InvalidProgram.Destroy();
        if (!bRejected)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/ShaderValidation] D3D accepted a pixel signature that skips the leading SV_Position vertex output.");
            return false;
        }
        TELOS_LOG(LogCore, Info,
            "[RenderTest/ShaderValidation] D3D correctly rejected the missing-SV_Position signature before RHI shader-module creation.");
    }

    constexpr const char* UnsupportedVertexInputSource = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float2 UV : TEXCOORD3;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput Input)
        {
            VertexOutput Output;
            Output.Position = float4(Input.Position, 1.0);
            Output.Color = float4(Input.UV, 0.0, 1.0);
            return Output;
        }
    )";

    FShaderProgram UnsupportedInputProgram;
    FShaderProgramSourceDesc UnsupportedInputSource =
        MakeSource(MatchingFragmentSource, "RenderTestUnsupportedVertexInput");
    UnsupportedInputSource.VertexSource = UnsupportedVertexInputSource;
    const bool bUnsupportedInputCreated =
        Factory->CreateProgram(*Device, UnsupportedInputSource, UnsupportedInputProgram);
    const bool bUnsupportedInputRejected =
        !bUnsupportedInputCreated && !UnsupportedInputProgram.IsValid();
    UnsupportedInputProgram.Destroy();
    if (!bUnsupportedInputRejected)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/ShaderValidation] Unsupported TEXCOORD3 vertex input was not rejected.");
        return false;
    }

    TELOS_LOG(LogCore, Info,
        "[RenderTest/ShaderValidation] Unsupported vertex attributes are rejected explicitly.");
    return true;
}

bool RRenderTestEngine::InitializeGraphicsResources()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    TestVertexBuffer = MakeShared<FVertexBuffer>();
    TestIndexBuffer = MakeShared<FIndexBuffer>();

    constexpr auto Vertices = MakeTestTriangleVertices();
    const auto Indices = MakeTestIndexBufferData();

    FRenderVertexBufferDesc VertexDesc;
    VertexDesc.DebugName = "RenderTestSharedTriangleVertices";
    VertexDesc.Size = static_cast<uint32_t>(sizeof(Vertices));
    VertexDesc.Layout.Stride = static_cast<uint16_t>(sizeof(FRenderTestVertex));
    VertexDesc.Layout.AttributeCount = 5;
    VertexDesc.Layout.Attributes[0] = {
        ERenderVertexElement::Position, ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Position))};
    VertexDesc.Layout.Attributes[1] = {
        ERenderVertexElement::Normal, ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Normal))};
    VertexDesc.Layout.Attributes[2] = {
        ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV0))};
    VertexDesc.Layout.Attributes[3] = {
        ERenderVertexElement::TexCoord1, ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV1))};
    VertexDesc.Layout.Attributes[4] = {
        ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Color))};

    FRenderIndexBufferDesc IndexDesc;
    IndexDesc.DebugName = "RenderTestSharedTriangleIndices";
    IndexDesc.Size = static_cast<uint32_t>(sizeof(Indices));

    bool bResourcesCreated = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &VertexDesc, Vertices, &IndexDesc, Indices, &bResourcesCreated]()
        {
            bResourcesCreated = Device->ExecuteRHICommand(
                [this, &VertexDesc, Vertices, &IndexDesc, Indices](IRHIDevice&)
                {
                    if (!RunShaderValidationTests())
                    {
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Shader validation regression tests failed.");
                        return false;
                    }
                    if (!TestVertexBuffer->Create(*GetRenderDevice(), VertexDesc, Vertices.data()))
                    {
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Failed to create the shared vertex buffer.");
                        return false;
                    }
                    if (!TestIndexBuffer->Create(*GetRenderDevice(), IndexDesc, Indices.data()))
                    {
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Failed to create the shared index buffer.");
                        return false;
                    }
                    return true;
                });
        });

    if (!bRenderThreadExecuted)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Could not execute graphics resource creation on the Render Thread.");
        return false;
    }
    if (!bResourcesCreated)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] The RHI resource-creation command failed; see the first resource error above.");
        return false;
    }
    return true;
}

bool RRenderTestEngine::CreatePrimitiveGrid()
{
    RWorld* World = GetWorld();
    if (!World || !StressMesh.IsValid() || !SceneMaterial.IsValid())
        return false;

    TestPrimitives.Reserve(TestPrimitiveCount);
    for (uint32_t Index = 0; Index < TestPrimitiveCount; ++Index)
    {
        WObject* Owner = World->SpawnObject<WObject>();
        if (!Owner)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to spawn owner object for primitive {}.", Index);
            return false;
        }

        WStaticMeshComponent* Primitive = NewObject<WStaticMeshComponent>(Owner);
        if (!Primitive)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to construct static-mesh component {}.", Index);
            return false;
        }

        if (!Primitive->SetViewProjectionUniformName("u_viewProjection")
            || !Primitive->SetStaticMesh(StressMesh.Get()))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to configure mesh or view-projection binding for primitive {}.",
                Index);
            return false;
        }

        const uint32_t PrimitiveOrdinal = Index / 2;
        const uint32_t TriangleRange = (Index % 2 == 0)
            ? PrimitiveOrdinal
            : TestUniqueDrawCount + (PrimitiveOrdinal % TestInterleavedBatchVariantCount);
        Primitive->SetIndexedGeometryRange(3, TriangleRange * 3);
        Primitive->SetWorldTransform(MakeStressWorldTransform(Index));
        Primitive->SetMaterial(SceneMaterial.Get());
        TestPrimitives.Add(Primitive);
    }

    return TestPrimitives.Num() == static_cast<int32_t>(TestPrimitiveCount);
}

bool RRenderTestEngine::CreateSingleMeshTriangleBenchmark()
{
    RWorld* World = GetWorld();
    FRenderDevice* Device = GetRenderDevice();
    if (!World || !Device || !Device->IsInitialized()
        || !ReferenceVertexColorMaterial.IsValid())
    {
        return false;
    }

    using FBenchmarkClock = std::chrono::steady_clock;
    const auto BuildStart = FBenchmarkClock::now();

    RStaticMesh* Mesh = NewObject<RStaticMesh>(World);
    if (!Mesh)
        return false;
    SingleMeshBenchmarkMesh = Mesh;
    if (!SingleMeshBenchmarkMesh.IsValid())
        return false;

    FRenderVertexLayout Layout;
    Layout.Stride = static_cast<uint16_t>(sizeof(FSingleMeshBenchmarkVertex));
    Layout.AttributeCount = 2;
    Layout.Attributes[0] = {
        ERenderVertexElement::Position,
        ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FSingleMeshBenchmarkVertex, Position))
    };
    Layout.Attributes[1] = {
        ERenderVertexElement::Color0,
        ERenderVertexFormat::UNorm8x4,
        static_cast<uint16_t>(offsetof(FSingleMeshBenchmarkVertex, Color))
    };

    // Keep peak CPU memory bounded: upload the position/color array into the
    // mesh's owned source data, then let this temporary array die before
    // allocating the much larger 32-bit index array.
    {
        TArray<FSingleMeshBenchmarkVertex> Vertices;
        Vertices.SetNum(static_cast<int32_t>(SingleMeshBenchmarkVertexCount));

        for (uint32_t Row = 0; Row <= SingleMeshBenchmarkCellsY; ++Row)
        {
            const float V = static_cast<float>(Row)
                / static_cast<float>(SingleMeshBenchmarkCellsY);
            for (uint32_t Column = 0; Column <= SingleMeshBenchmarkCellsX; ++Column)
            {
                const float U = static_cast<float>(Column)
                    / static_cast<float>(SingleMeshBenchmarkCellsX);
                const uint32_t VertexIndex =
                    Row * SingleMeshBenchmarkVertexWidth + Column;
                FSingleMeshBenchmarkVertex& Vertex =
                    Vertices[static_cast<int32_t>(VertexIndex)];

                // Same plane and extents as the existing reference triangle,
                // facing the render-test camera along +X.
                Vertex.Position[0] = 5.0f;
                Vertex.Position[1] = (U - 0.5f) * 5.0f;
                Vertex.Position[2] = (V - 0.5f) * 3.0f;
                Vertex.Color[0] = static_cast<uint8_t>(U * 255.0f);
                Vertex.Color[1] = static_cast<uint8_t>(V * 255.0f);
                Vertex.Color[2] = static_cast<uint8_t>((1.0f - U) * 255.0f);
                Vertex.Color[3] = 255;
            }
        }

        if (!Mesh->SetVertexData(
                Layout, Vertices.GetData(),
                SingleMeshBenchmarkVertexCount, "RenderTest20MTriangleVertices"))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/MeshBenchmark] Failed to create the {}-vertex source buffer.",
                SingleMeshBenchmarkVertexCount);
            SingleMeshBenchmarkMesh.Reset();
            Destroy(Mesh);
            return false;
        }
    }

    {
        TArray<uint32_t> Indices;
        Indices.SetNum(static_cast<int32_t>(SingleMeshBenchmarkIndexCount));
        for (uint32_t Row = 0; Row < SingleMeshBenchmarkCellsY; ++Row)
        {
            for (uint32_t Column = 0; Column < SingleMeshBenchmarkCellsX; ++Column)
            {
                const uint32_t FirstVertex =
                    Row * SingleMeshBenchmarkVertexWidth + Column;
                const uint32_t UpperVertex = FirstVertex + SingleMeshBenchmarkVertexWidth;
                const uint32_t FirstIndex =
                    (Row * SingleMeshBenchmarkCellsX + Column) * 6;

                // Two consistently wound triangles per quad. All triangles
                // share grid vertices, so this is a real indexed mesh rather
                // than 60 million duplicated position records.
                Indices[static_cast<int32_t>(FirstIndex + 0)] = FirstVertex;
                Indices[static_cast<int32_t>(FirstIndex + 1)] = FirstVertex + 1;
                Indices[static_cast<int32_t>(FirstIndex + 2)] = UpperVertex + 1;
                Indices[static_cast<int32_t>(FirstIndex + 3)] = FirstVertex;
                Indices[static_cast<int32_t>(FirstIndex + 4)] = UpperVertex + 1;
                Indices[static_cast<int32_t>(FirstIndex + 5)] = UpperVertex;
            }
        }

        if (!Mesh->SetIndexData(
                Indices.GetData(), SingleMeshBenchmarkIndexCount, true,
                "RenderTest20MTriangleIndices"))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/MeshBenchmark] Failed to create the {}-index 32-bit buffer.",
                SingleMeshBenchmarkIndexCount);
            SingleMeshBenchmarkMesh.Reset();
            Destroy(Mesh);
            return false;
        }
    }

    Mesh->SetBounds(
        FVector3f(5.0f, 0.0f, 0.0f),
        std::sqrt(2.5f * 2.5f + 1.5f * 1.5f));

    WObject* Owner = World->SpawnObject<WObject>();
    if (!Owner)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/MeshBenchmark] Failed to create the single-mesh owner.");
        SingleMeshBenchmarkMesh.Reset();
        Destroy(Mesh);
        return false;
    }

    WStaticMeshComponent* Primitive = NewObject<WStaticMeshComponent>(Owner);
    if (!Primitive
        || !Primitive->SetViewProjectionUniformName("u_viewProjection")
        || !Primitive->SetStaticMesh(Mesh))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/MeshBenchmark] Failed to register the 20-million-triangle mesh.");
        SingleMeshBenchmarkMesh.Reset();
        Destroy(Mesh);
        Destroy(Owner);
        return false;
    }
    Primitive->SetMaterial(ReferenceVertexColorMaterial.Get());

    const double BuildMilliseconds =
        std::chrono::duration<double, std::milli>(
            FBenchmarkClock::now() - BuildStart).count();
    constexpr uint64_t VertexBytes =
        static_cast<uint64_t>(SingleMeshBenchmarkVertexCount)
        * sizeof(FSingleMeshBenchmarkVertex);
    constexpr uint64_t IndexBytes =
        static_cast<uint64_t>(SingleMeshBenchmarkIndexCount) * sizeof(uint32_t);
    TELOS_LOG(LogCore, Info,
        "[RenderTest/MeshBenchmark] Ready: triangles={} vertices={} indices={} "
        "indexFormat=uint32 vertexBufferMiB={:.2f} indexBufferMiB={:.2f} "
        "meshReadyMs={:.2f} draws=1",
        SingleMeshBenchmarkTriangleCount,
        SingleMeshBenchmarkVertexCount,
        SingleMeshBenchmarkIndexCount,
        static_cast<double>(VertexBytes) / (1024.0 * 1024.0),
        static_cast<double>(IndexBytes) / (1024.0 * 1024.0),
        BuildMilliseconds);
    return true;
}

bool RRenderTestEngine::InitializeOffscreenViewports()
{
    FRenderDevice* Device = GetRenderDevice();
    FSceneViewportManager* ViewportManager = GetSceneViewportManager();
    RWorld* World = GetWorld();
    if (!Device || !ViewportManager || !World)
        return false;

    FSceneViewportDefinition Definition;
    Definition.DebugName = "RenderTestOffscreenSceneA";
    Definition.ClearColor = FLinearColor(0.025f, 0.035f, 0.05f, 1.0f);
    OffscreenViewportA = ViewportManager->CreateOffscreenViewport(
        Definition, TestTargetWidth, TestTargetHeight, *Device, World);
    if (!OffscreenViewportA.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Failed to create offscreen scene viewport A.");
        return false;
    }

    Definition.DebugName = "RenderTestOffscreenSceneB";
    OffscreenViewportB = ViewportManager->CreateOffscreenViewport(
        Definition, TestTargetWidth, TestTargetHeight, *Device, World);
    if (!OffscreenViewportB.IsValid())
    {
        ViewportManager->DestroyViewport(*OffscreenViewportA);
        OffscreenViewportA.Reset();
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Failed to create offscreen scene viewport B.");
        return false;
    }
    return true;
}

bool RRenderTestEngine::InitializeComputeTest()
{
    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* ShaderFactory = GetShaderProgramFactory();
    if (!Device || !ShaderFactory)
        return false;

    bool bComputeSupported = false;
    bool bCapabilityQuerySucceeded = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [Device, &bComputeSupported, &bCapabilityQuerySucceeded]()
        {
            bCapabilityQuerySucceeded = Device->ExecuteRHICommand(
                [&bComputeSupported](IRHIDevice& RHI)
                {
                    bComputeSupported = RHI.GetCapabilities().bComputeShaders;
                    return true;
                });
        });
    if (!bRenderThreadExecuted || !bCapabilityQuerySucceeded)
        return false;

    if (!bComputeSupported)
        return true;

    TSharedPtr<FShaderProgram> Program = MakeShared<FShaderProgram>();
    TSharedPtr<FStorageBuffer> OutputBuffer = MakeShared<FStorageBuffer>();
    ComputePass = MakeUnique<FComputePass>();

    const FShaderProgramSourceDesc Source = MakeComputeProgramSource();

    bool bSubmitted = false;
    const bool bInitialized = ExecuteRenderThreadCommand(
        [this, Device, &Program, &OutputBuffer, &Source, ShaderFactory, &bSubmitted]()
        {
            bSubmitted = Device->ExecuteRHICommand(
                [this, &Program, &OutputBuffer, &Source, ShaderFactory](IRHIDevice&)
                {
                    FRHIStorageBufferDesc BufferDesc;
                    BufferDesc.Size = static_cast<uint64_t>(TestComputeGroupCount) * 64u * sizeof(uint32_t);
                    BufferDesc.DebugName = "RenderTestComputeOutput";

                    if (!ShaderFactory->CreateProgram(*GetRenderDevice(), Source, *Program)
                        || !Program->IsValid()
                        || !OutputBuffer->Create(*GetRenderDevice(), BufferDesc)
                        || !ComputePass->Create(*GetRenderDevice(), "RenderTestComputePass")
                        || !ComputePass->Begin()
                        || !ComputePass->BindProgram(Program))
                    {
                        return false;
                    }

                    const FShaderProgramParameter* OutputParameter = Program->FindParameter("u_Output");
                    if (!OutputParameter
                        || !ComputePass->BindStorageBuffer(
                            OutputParameter->RegisterSpace,
                            OutputParameter->BindingIndex,
                            OutputBuffer)
                        || !ComputePass->Dispatch(TestComputeGroupCount, 1, 1)
                        || !ComputePass->End())
                    {
                        return false;
                    }

                    // Drop all external ownership before Begin waits the submitted
                    // dispatch fence. FComputePass must be the sole resource owner.
                    Program.Reset();
                    OutputBuffer.Reset();

                    if (!ComputePass->Begin())
                        return false;
                    return ComputePass->End();
                });
        });

    if (!bInitialized || !bSubmitted)
    {
        // A failed setup may still have created native program/buffer objects.
        // Destroy every partial object on the same Render/RHI owner as creation.
        bool bCleanupSucceeded = false;
        const bool bCleanupExecuted = ExecuteRenderThreadCommand(
            [this, Device, &Program, &OutputBuffer, &bCleanupSucceeded]()
            {
                bCleanupSucceeded = Device->ExecuteRHICommand(
                    [this, &Program, &OutputBuffer](IRHIDevice&)
                    {
                        ComputePass.Reset();
                        Program.Reset();
                        OutputBuffer.Reset();
                        return true;
                    });
            });
        if (!bCleanupExecuted || !bCleanupSucceeded)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to marshal partial compute-test cleanup to the Render Thread.");
        }
        return false;
    }

    return true;
}

bool RRenderTestEngine::RunCopyQueueTest()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    bool bCopied = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [Device, &bCopied]()
        {
            bCopied = Device->ExecuteRHICommand([](IRHIDevice& RHI)
            {
                IRHICommandQueue* CopyQueue = RHI.GetCommandQueue(ERHICommandQueueType::Copy);
                if (!CopyQueue)
                {
                    return true;
                }

                constexpr uint64_t ByteCount = 1024ull * 1024ull;
                TArray<uint8_t> SourceBytes;
                TArray<uint8_t> ReadbackBytes;
                SourceBytes.SetNum(static_cast<int32_t>(ByteCount));
                ReadbackBytes.SetNum(static_cast<int32_t>(ByteCount));
                for (int32_t Index = 0; Index < static_cast<int32_t>(ByteCount); ++Index)
                    SourceBytes[Index] = static_cast<uint8_t>(
                        (static_cast<uint32_t>(Index) * 37u + 11u) & 0xffu);

                FRHIBufferCreateDesc SourceDesc;
                SourceDesc.Size = ByteCount;
                SourceDesc.Usage = ERHIBufferUsageFlags::TransferSource;
                SourceDesc.bHostVisible = true;
                SourceDesc.DebugName = "RenderTestCopySource";

                FRHIBufferCreateDesc DestinationDesc;
                DestinationDesc.Size = ByteCount;
                DestinationDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
                DestinationDesc.bHostReadable = true;
                DestinationDesc.DebugName = "RenderTestCopyReadback";

                TUniquePtr<IRHIBuffer> Source = RHI.CreateBuffer(SourceDesc, SourceBytes.GetData());
                TUniquePtr<IRHIBuffer> Destination = RHI.CreateBuffer(DestinationDesc);
                TUniquePtr<IRHICommandAllocator> Allocator =
                    RHI.CreateCommandAllocator(ERHICommandQueueType::Copy);
                if (!Source.IsValid() || !Destination.IsValid() || !Allocator.IsValid())
                    return false;

                TUniquePtr<IRHICommandList> CommandList =
                    RHI.CreateCommandList(ERHICommandQueueType::Copy, *Allocator);
                TUniquePtr<IRHIFence> Fence = RHI.CreateFence();
                if (!CommandList.IsValid() || !Fence.IsValid() || !CommandList->Begin())
                    return false;

                // These buffers use D3D12's fixed-state upload/readback heaps:
                // HOST_UPLOAD is permanently GENERIC_READ and HOST_READBACK is
                // permanently COPY_DEST. They must not be transitioned with
                // resource barriers on the copy queue.
                TELOS_LOG(LogCore, Verbose, "[TRACE] copy: record start");
                if (!CommandList->CopyBuffer(*Destination, 0, *Source, 0, ByteCount))
                {
                    TELOS_LOG(LogCore, Error, "[TRACE] copy: CopyBuffer failed");
                    return false;
                }
                TELOS_LOG(LogCore, Verbose, "[TRACE] copy: before End");
                if (!CommandList->End())
                {
                    TELOS_LOG(LogCore, Error, "[TRACE] copy: End failed");
                    return false;
                }
                TELOS_LOG(LogCore, Verbose, "[TRACE] copy: after End");

                FRHIQueueSubmitDesc SubmitDesc;
                SubmitDesc.CommandLists.Add(CommandList.Get());
                FRHIQueueFencePoint Signal;
                Signal.Fence = Fence.Get();
                Signal.Value = 1;
                SubmitDesc.Signals.Add(Signal);
                if (!RHIIsSuccess(CopyQueue->Submit(SubmitDesc)))
                    return false;

                // Exercise backend retirement: the source wrapper is released while its
                // submitted copy still references the native resource.
                Source.Reset();

                if (!RHIIsSuccess(Fence->Wait(1, UINT64_MAX)))
                {
                    RHI.WaitIdle();
                    return false;
                }

                if (!Destination->Readback(0, ReadbackBytes.GetData(), ByteCount))
                    return false;

                for (int32_t Index = 0; Index < static_cast<int32_t>(ByteCount); ++Index)
                    if (ReadbackBytes[Index] != SourceBytes[Index])
                        return false;

                TELOS_LOG(LogCore, Verbose, "[TRACE] copy: success");
                return true;
            });
        });
    TELOS_LOG(LogCore, Verbose, "[TRACE] copy: command returned");

    if (!bRenderThreadExecuted)
        bCopied = false;

    if (!bCopied)
        TELOS_LOG(LogCore, Error, "[RenderTest] Copy-queue buffer transfer/readback test failed.");
    return bCopied;
}

bool RRenderTestEngine::ValidateOffscreenReadback(FSceneViewport& Viewport)
{
    FRenderDevice* Device = GetRenderDevice();
    FTexture* ColorTexture = Viewport.GetSceneTexture();
    FTexture2D* NeutralTexture = NeutralTextureAsset.IsValid()
        ? NeutralTextureAsset->GetTextureResource()
        : nullptr;
    const FIntRect ViewRect = Viewport.GetRect();
    const uint32_t Width = ViewRect.Width() > 0
        ? static_cast<uint32_t>(ViewRect.Width()) : 0;
    const uint32_t Height = ViewRect.Height() > 0
        ? static_cast<uint32_t>(ViewRect.Height()) : 0;
    if (!Device || !ColorTexture || !ColorTexture->GetRHITexture()
        || !NeutralTexture || !NeutralTexture->GetRHITexture()
        || Width == 0 || Height == 0)
        return false;
    IRHITexture* SourceTextureResource = NeutralTexture->GetRHITexture();

    bool bReadbackValid = false;
    bool bDetailedFailureLogged = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, ColorTexture, SourceTextureResource, Width, Height,
            &bReadbackValid, &bDetailedFailureLogged]()
        {
            bReadbackValid = Device->ExecuteRHICommand(
                [this, ColorTexture, SourceTextureResource, Width, Height,
                    &bDetailedFailureLogged](IRHIDevice& RHI)
                {
                    IRHICommandQueue* CopyQueue =
                        RHI.GetCommandQueue(ERHICommandQueueType::Copy);
                    if (!CopyQueue || !SourceTextureResource)
                    {
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Copy queue or authored material texture unavailable; required readback cannot run.");
                        return false;
                    }

                    constexpr uint32_t BytesPerPixel = 4; // Scene viewport target is BGRA8.
                    const uint64_t MinimumRowPitch =
                        static_cast<uint64_t>(Width) * BytesPerPixel;
                    const uint32_t RowAlignment = std::max(
                        1u, RHI.GetCapabilities().TextureTransferRowPitchAlignment);
                    const uint64_t RowPitch =
                        ((MinimumRowPitch + RowAlignment - 1) / RowAlignment) * RowAlignment;
                    const uint32_t SliceAlignment = std::max(
                        1u, RHI.GetCapabilities().TextureTransferSlicePitchAlignment);
                    const uint64_t MinimumSlicePitch = RowPitch * Height;
                    const uint64_t SlicePitch =
                        ((MinimumSlicePitch + SliceAlignment - 1) / SliceAlignment) * SliceAlignment;
                    if (RowPitch > UINT32_MAX || SlicePitch > UINT32_MAX)
                        return false;

                    FRHITextureDataLayout Layout;
                    Layout.RowPitch = static_cast<uint32_t>(RowPitch);
                    Layout.SlicePitch = static_cast<uint32_t>(SlicePitch);

                    FRHITextureRegion Region;
                    Region.Width = Width;
                    Region.Height = Height;
                    Region.Depth = 1;

                    FRHIBufferCreateDesc ReadbackDesc;
                    ReadbackDesc.Size = SlicePitch;
                    ReadbackDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
                    ReadbackDesc.bHostReadable = true;
                    ReadbackDesc.DebugName = "RenderTestOffscreenReadback";

                    const uint64_t TextureRowPitch =
                        ((BytesPerPixel + RowAlignment - 1) / RowAlignment) * RowAlignment;
                    const uint64_t TextureSlicePitch =
                        ((TextureRowPitch + SliceAlignment - 1) / SliceAlignment) * SliceAlignment;
                    if (TextureRowPitch > UINT32_MAX || TextureSlicePitch > UINT32_MAX)
                        return false;

                    FRHITextureDataLayout MaterialTextureLayout;
                    MaterialTextureLayout.RowPitch = static_cast<uint32_t>(TextureRowPitch);
                    MaterialTextureLayout.SlicePitch = static_cast<uint32_t>(TextureSlicePitch);

                    FRHITextureRegion MaterialTextureRegion;
                    MaterialTextureRegion.Width = 1;
                    MaterialTextureRegion.Height = 1;
                    MaterialTextureRegion.Depth = 1;

                    FRHIBufferCreateDesc MaterialTextureReadbackDesc;
                    MaterialTextureReadbackDesc.Size = TextureSlicePitch;
                    MaterialTextureReadbackDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
                    MaterialTextureReadbackDesc.bHostReadable = true;
                    MaterialTextureReadbackDesc.DebugName = "RenderTestAuthoredMaterialTextureReadback";

                    TUniquePtr<IRHIBuffer> ReadbackBuffer = RHI.CreateBuffer(ReadbackDesc);
                    TUniquePtr<IRHIBuffer> MaterialTextureReadbackBuffer =
                        RHI.CreateBuffer(MaterialTextureReadbackDesc);
                    TUniquePtr<IRHICommandAllocator> Allocator =
                        RHI.CreateCommandAllocator(ERHICommandQueueType::Copy);
                    if (!ReadbackBuffer.IsValid() || !MaterialTextureReadbackBuffer.IsValid()
                        || !Allocator.IsValid())
                        return false;

                    TUniquePtr<IRHICommandList> CommandList =
                        RHI.CreateCommandList(ERHICommandQueueType::Copy, *Allocator);
                    TUniquePtr<IRHIFence> Fence = RHI.CreateFence();
                    IRHITexture* SourceTexture = ColorTexture->GetRHITexture();
                    if (!CommandList.IsValid() || !Fence.IsValid() || !SourceTexture
                        || !CommandList->Begin())
                    {
                        return false;
                    }

                    FRHIResourceBarrierDesc ToCopySource;
                    ToCopySource.Resource = SourceTexture;
                    ToCopySource.Before = ERHIResourceState::ShaderResource;
                    ToCopySource.After = ERHIResourceState::CopySource;

                    FRHIResourceBarrierDesc BackToShaderResource;
                    BackToShaderResource.Resource = SourceTexture;
                    BackToShaderResource.Before = ERHIResourceState::CopySource;
                    BackToShaderResource.After = ERHIResourceState::ShaderResource;

                    FRHIResourceBarrierDesc MaterialTextureToCopySource;
                    MaterialTextureToCopySource.Resource = SourceTextureResource;
                    MaterialTextureToCopySource.Before = ERHIResourceState::ShaderResource;
                    MaterialTextureToCopySource.After = ERHIResourceState::CopySource;

                    FRHIResourceBarrierDesc MaterialTextureBackToShaderResource;
                    MaterialTextureBackToShaderResource.Resource = SourceTextureResource;
                    MaterialTextureBackToShaderResource.Before = ERHIResourceState::CopySource;
                    MaterialTextureBackToShaderResource.After = ERHIResourceState::ShaderResource;

                    if (!CommandList->ResourceBarrier(&ToCopySource, 1)
                        || !CommandList->ResourceBarrier(&MaterialTextureToCopySource, 1)
                        || !CommandList->CopyTextureToBuffer(
                            *ReadbackBuffer, Layout, *SourceTexture, Region)
                        || !CommandList->CopyTextureToBuffer(
                            *MaterialTextureReadbackBuffer, MaterialTextureLayout,
                            *SourceTextureResource, MaterialTextureRegion)
                        || !CommandList->ResourceBarrier(&BackToShaderResource, 1)
                        || !CommandList->ResourceBarrier(&MaterialTextureBackToShaderResource, 1)
                        || !CommandList->End())
                    {
                        return false;
                    }

                    FRHIQueueSubmitDesc SubmitDesc;
                    SubmitDesc.CommandLists.Add(CommandList.Get());

                    IRHIFence* GraphicsFence = GetRenderDevice()->GetGraphicsRetirementFence();
                    const uint64_t GraphicsValue =
                        GetRenderDevice()->GetLastGraphicsRetirementValue();
                    if (GraphicsFence && GraphicsValue)
                    {
                        FRHIQueueFencePoint GraphicsWait;
                        GraphicsWait.Fence = GraphicsFence;
                        GraphicsWait.Value = GraphicsValue;
                        SubmitDesc.Waits.Add(GraphicsWait);
                    }
                    else
                    {
                        // The global timeline is optional. Preserve correctness with the
                        // device-wide fallback before reading the color attachment.
                        RHI.WaitIdle();
                    }

                    FRHIQueueFencePoint Signal;
                    Signal.Fence = Fence.Get();
                    Signal.Value = 1;
                    SubmitDesc.Signals.Add(Signal);
                    if (!RHIIsSuccess(CopyQueue->Submit(SubmitDesc)))
                        return false;

                    if (!RHIIsSuccess(Fence->Wait(1, UINT64_MAX)))
                    {
                        RHI.WaitIdle();
                        return false;
                    }

                    TArray<uint8_t> Pixels;
                    TArray<uint8_t> MaterialTexturePixels;
                    Pixels.SetNum(static_cast<int32_t>(SlicePitch));
                    MaterialTexturePixels.SetNum(static_cast<int32_t>(TextureSlicePitch));
                    if (!ReadbackBuffer->Readback(0, Pixels.GetData(), SlicePitch)
                        || !MaterialTextureReadbackBuffer->Readback(
                            0, MaterialTexturePixels.GetData(), TextureSlicePitch))
                        return false;

                    const uint8_t SourceR = MaterialTexturePixels[0];
                    const uint8_t SourceG = MaterialTexturePixels[1];
                    const uint8_t SourceB = MaterialTexturePixels[2];
                    const uint8_t SourceA = MaterialTexturePixels[3];
                    const bool bSourceTextureIsNeutralGray =
                        SourceR == 192 && SourceG == 192 && SourceB == 192 && SourceA == 255;
                    uint64_t ColoredPixelCount = 0;
                    uint8_t MinColor[3] = { 255, 255, 255 };
                    uint8_t MaxColor[3] = { 0, 0, 0 };
                    uint32_t MinX = Width;
                    uint32_t MinY = Height;
                    uint32_t MaxX = 0;
                    uint32_t MaxY = 0;
                    for (uint32_t Y = 0; Y < Height; ++Y)
                    {
                        for (uint32_t X = 0; X < Width; ++X)
                        {
                            const size_t Offset = static_cast<size_t>(Y) * Layout.RowPitch
                                + static_cast<size_t>(X) * BytesPerPixel;
                            const int32_t PixelOffset = static_cast<int32_t>(Offset);
                            const uint8_t R = Pixels[PixelOffset + 0];
                            const uint8_t G = Pixels[PixelOffset + 1];
                            const uint8_t B = Pixels[PixelOffset + 2];
                            if (R > 32 || G > 32 || B > 32)
                            {
                                ++ColoredPixelCount;
                                MinColor[0] = std::min(MinColor[0], R);
                                MinColor[1] = std::min(MinColor[1], G);
                                MinColor[2] = std::min(MinColor[2], B);
                                MaxColor[0] = std::max(MaxColor[0], R);
                                MaxColor[1] = std::max(MaxColor[1], G);
                                MaxColor[2] = std::max(MaxColor[2], B);
                                MinX = std::min(MinX, X);
                                MinY = std::min(MinY, Y);
                                MaxX = std::max(MaxX, X);
                                MaxY = std::max(MaxY, Y);
                            }
                        }
                    }

                    const uint32_t ColoredWidth =
                        ColoredPixelCount ? MaxX - MinX + 1 : 0;
                    const uint32_t ColoredHeight =
                        ColoredPixelCount ? MaxY - MinY + 1 : 0;
                    const bool bProceduralColorVariation = ColoredPixelCount > 0
                        && ((static_cast<uint32_t>(MaxColor[0]) - MinColor[0] >= 12)
                            || (static_cast<uint32_t>(MaxColor[1]) - MinColor[1] >= 12)
                            || (static_cast<uint32_t>(MaxColor[2]) - MinColor[2] >= 12));
                    // The source texel remains a known neutral gray. The rendered
                    // result must cover the expected geometry and show a wider RGB
                    // range, proving the procedural field, vertex color and lighting
                    // inputs all contribute to the material output.
                    const bool bPassed = bSourceTextureIsNeutralGray
                        && ColoredPixelCount >= 100
                        && ColoredWidth >= 250
                        && ColoredHeight >= 80
                        && bProceduralColorVariation;
                    if (!bPassed)
                    {
                        bDetailedFailureLogged = true;
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Offscreen readback failed: source RGBA={} {} {} {} "
                            "(expected 192 192 192 255); non-clear pixels={}, bounds={}x{}, "
                            "RGB range R={}..{}, G={}..{}, B={}..{}, variation={}.",
                            SourceR, SourceG, SourceB, SourceA,
                            ColoredPixelCount, ColoredWidth, ColoredHeight,
                            MinColor[0], MaxColor[0], MinColor[1], MaxColor[1],
                            MinColor[2], MaxColor[2], bProceduralColorVariation);
                    }
                    return bPassed;
                });
        });

    if ((!bRenderThreadExecuted || !bReadbackValid) && !bDetailedFailureLogged)
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Offscreen pixel readback could not complete or validate the rendered workload.");
    return bReadbackValid;
}

bool RRenderTestEngine::ReplaceVertexBuffer()
{
    if (!VertexReplacementMesh.IsValid() || TestPrimitives.IsEmpty())
        return false;
    for (WStaticMeshComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetStaticMesh(VertexReplacementMesh.Get());
    return true;
}

bool RRenderTestEngine::ReplaceIndexBuffer()
{
    if (!IndexReplacementMesh.IsValid() || TestPrimitives.IsEmpty())
        return false;
    for (WStaticMeshComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetStaticMesh(IndexReplacementMesh.Get());
    return true;
}

bool RRenderTestEngine::ReplaceTexture()
{
    if (!TextureReplacementMaterial.IsValid() || TestPrimitives.IsEmpty())
        return false;
    for (WStaticMeshComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetMaterial(TextureReplacementMaterial.Get());
    return true;
}

bool RRenderTestEngine::ReplaceProgram()
{
    if (!ShaderReplacementMaterial.IsValid() || TestPrimitives.IsEmpty())
        return false;
    for (WStaticMeshComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetMaterial(ShaderReplacementMaterial.Get());
    return true;
}

void RRenderTestEngine::Tick(const FFrameTime& FrameTime)
{
    RDefaultEngine::Tick(FrameTime);
    if (!bRenderTestsInitialized || !GetRenderDevice() || !GetRenderDevice()->IsInitialized()
        || SingleMeshTriangleBenchmark)
    {
        return;
    }

    ++TestFrameNumber;
    const bool bRunOffscreenStress =
        ContinuousOffscreenStress || TestFrameNumber <= 5;
    if (OffscreenViewportA.IsValid())
        OffscreenViewportA->SetRenderEnabled(bRunOffscreenStress);
    if (OffscreenViewportB.IsValid())
        OffscreenViewportB->SetRenderEnabled(bRunOffscreenStress);

    // Base Tick already enqueued the current scene-render command. This synchronous
    // readback follows that command and validates SceneRenderer's offscreen output.
    if (TestFrameNumber == 2 && !bOffscreenReadbackAttempted
        && OffscreenViewportA.IsValid())
    {
        bOffscreenReadbackAttempted = true;
        if (!ValidateOffscreenReadback(*OffscreenViewportA))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Scene-rendered offscreen readback validation failed.");
        }
    }

    if (TestFrameNumber == 4 && ComputePass.IsValid())
    {
        bool bComputeFencePassed = false;
        const bool bRenderThreadExecuted = ExecuteRenderThreadCommand([this, &bComputeFencePassed]()
        {
            bComputeFencePassed = GetRenderDevice()->ExecuteRHICommand([this](IRHIDevice&)
            {
                if (!ComputePass->Begin())
                    return false;
                return ComputePass->End();
            });
        });
        bComputeFencePassed = bComputeFencePassed && bRenderThreadExecuted;
        if (!bComputeFencePassed)
            TELOS_LOG(LogCore, Error, "[RenderTest] Compute resource retention fence failed.");
    }

    if (TestFrameNumber == 2 && !ReplaceVertexBuffer())
        TELOS_LOG(LogCore, Error, "[RenderTest] Vertex buffer replacement failed.");
    if (TestFrameNumber == 3 && !ReplaceIndexBuffer())
        TELOS_LOG(LogCore, Error, "[RenderTest] Index buffer replacement failed.");
    if (TestFrameNumber == 4 && !ReplaceTexture())
        TELOS_LOG(LogCore, Error, "[RenderTest] Texture replacement failed.");
    if (TestFrameNumber == 5 && !ReplaceProgram())
        TELOS_LOG(LogCore, Error, "[RenderTest] Program replacement failed.");
}

void RRenderTestEngine::Shutdown()
{
    bRenderTestsInitialized = false;
    TestPrimitives.Empty();

    if (GetRenderDevice() && GetRenderDevice()->IsInitialized())
    {
        ExecuteRenderThreadCommand([this]()
        {
            if (FRenderDevice* Device = GetRenderDevice())
            {
                Device->ExecuteRHICommand([this](IRHIDevice&)
                {
                    ComputePass.Reset();
                    return true;
                });
            }
        });
    }

    // The viewport manager owns both targets and destroys them after draining
    // prepared frames during base Engine shutdown.
    OffscreenViewportA.Reset();
    OffscreenViewportB.Reset();
    TestIndexBuffer.Reset();
    TestVertexBuffer.Reset();

    SingleMeshBenchmarkMesh.Reset();
    LightingCubeMaterial.Reset();
    ReferenceMesh.Reset();
    ReferenceVertexColorMaterial.Reset();
    StressMesh.Reset();
    VertexReplacementMesh.Reset();
    IndexReplacementMesh.Reset();
    NeutralTextureAsset.Reset();
    AccentTextureAsset.Reset();
    SceneMaterial.Reset();
    TextureReplacementMaterial.Reset();
    ShaderReplacementMaterial.Reset();

    RDefaultEngine::Shutdown();
}