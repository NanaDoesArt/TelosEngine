#include "Input/SurfaceInputRouter.h"

void FSurfaceInputRouter::AddInputTarget(ISurfaceInputTarget& Target)
{
    for (ISurfaceInputTarget* Existing : InputTargets)
        if (Existing == &Target)
            return;

    int32_t InsertIndex = InputTargets.Num();
    for (int32_t Index = 0; Index < InputTargets.Num(); ++Index)
    {
        if (Target.GetInputPriority() < InputTargets[Index]->GetInputPriority())
        {
            InsertIndex = Index;
            break;
        }
    }

    InputTargets.Emplace(nullptr);
    for (int32_t Index = InputTargets.Num() - 1; Index > InsertIndex; --Index)
        InputTargets[Index] = InputTargets[Index - 1];
    InputTargets[InsertIndex] = &Target;
}

bool FSurfaceInputRouter::RemoveInputTarget(ISurfaceInputTarget& Target)
{
    for (int32_t Index = 0; Index < InputTargets.Num(); ++Index)
    {
        if (InputTargets[Index] != &Target)
            continue;

        // Unregister first so focus/hover callbacks can safely trigger teardown
        // without recursively trying to remove the same target.
        InputTargets.RemoveAt(Index);
        if (FocusedTarget == &Target)
            SetFocusedTarget(nullptr);
        if (CapturedTarget == &Target)
        {
            CapturedTarget = nullptr;
            bCaptureReleaseRequested = true;
        }
        if (HoveredTarget == &Target)
            SetHoveredTarget(nullptr);
        if (FocusBeforeModal == &Target)
            FocusBeforeModal = nullptr;
        if (ActiveModalTarget == &Target)
        {
            ActiveModalTarget = nullptr;
            ISurfaceInputTarget* RestoreTarget = FocusBeforeModal;
            FocusBeforeModal = nullptr;
            if (!FocusedTarget)
                SetFocusedTarget(ContainsInputTarget(RestoreTarget) ? RestoreTarget : nullptr);
        }
        return true;
    }
    return false;
}


FIntPoint FSurfaceInputRouter::ToLogicalPoint(const FVector2f& SurfacePoint) const
{
    const FVector2f LogicalPoint = CoordinateSpace.PhysicalToLogical(SurfacePoint);
    return FIntPoint(
        static_cast<int32_t>(LogicalPoint.X),
        static_cast<int32_t>(LogicalPoint.Y));
}

void FSurfaceInputRouter::SetFocusedTarget(ISurfaceInputTarget* Target)
{
    // Focus callbacks may synchronously request another focus transition.
    // The most recent request wins; an outer transition must not overwrite it.
    const uint64_t ChangeSerial = ++FocusChangeSerial;
    if (FocusedTarget == Target)
        return;

    ISurfaceInputTarget* Previous = FocusedTarget;
    FocusedTarget = nullptr;
    if (Previous)
        Previous->OnSurfaceFocusChanged(false);

    if (FocusChangeSerial != ChangeSerial)
        return;

    if (Target && ContainsInputTarget(Target) && Target->IsInputTargetValid())
    {
        FocusedTarget = Target;
        Target->OnSurfaceFocusChanged(true);
    }
}

bool FSurfaceInputRouter::FocusInputTarget(ISurfaceInputTarget& Target)
{
    if (!ContainsInputTarget(&Target) || !Target.IsInputTargetValid())
        return false;
    SetFocusedTarget(&Target);
    return FocusedTarget == &Target;
}

void FSurfaceInputRouter::ClearInputFocus()
{
    SetFocusedTarget(nullptr);
}

void FSurfaceInputRouter::SetHoveredTarget(ISurfaceInputTarget* Target)
{
    // Hover callbacks can also re-enter routing (for example by removing a
    // layer). Do not let the older transition restore a stale hovered target.
    const uint64_t ChangeSerial = ++HoverChangeSerial;
    if (HoveredTarget == Target)
        return;

    ISurfaceInputTarget* Previous = HoveredTarget;
    HoveredTarget = nullptr;
    if (Previous)
        Previous->OnSurfaceHoverChanged(false);

    if (HoverChangeSerial != ChangeSerial)
        return;

    if (Target && ContainsInputTarget(Target) && Target->IsInputTargetValid())
    {
        HoveredTarget = Target;
        Target->OnSurfaceHoverChanged(true);
    }
}

bool FSurfaceInputRouter::ContainsInputTarget(const ISurfaceInputTarget* Target) const
{
    for (const ISurfaceInputTarget* Existing : InputTargets)
        if (Existing == Target)
            return true;
    return false;
}

void FSurfaceInputRouter::UpdateModalFocus(ISurfaceInputTarget* ModalTarget)
{
    if (ModalTarget && ContainsInputTarget(ModalTarget))
    {
        if (!ActiveModalTarget)
            FocusBeforeModal = FocusedTarget;
        ActiveModalTarget = ModalTarget;
        if (FocusedTarget != ModalTarget)
            SetFocusedTarget(ModalTarget);
        if (!ContainsInputTarget(ModalTarget))
            ActiveModalTarget = nullptr;
        return;
    }

    if (!ActiveModalTarget)
        return;

    ISurfaceInputTarget* PreviousModal = ActiveModalTarget;
    ISurfaceInputTarget* RestoreTarget = FocusBeforeModal;
    ActiveModalTarget = nullptr;
    FocusBeforeModal = nullptr;

    if (FocusedTarget == PreviousModal || !FocusedTarget)
        SetFocusedTarget(ContainsInputTarget(RestoreTarget) ? RestoreTarget : nullptr);
}

bool FSurfaceInputRouter::CaptureFocusedTarget()
{
    return FocusedTarget && CapturePointer(*FocusedTarget);
}

bool FSurfaceInputRouter::CapturePointer(ISurfaceInputTarget& Target)
{
    if (!Target.IsInputTargetValid())
        return false;
    bool bRegistered = false;
    for (ISurfaceInputTarget* Existing : InputTargets)
        if (Existing == &Target)
            bRegistered = true;
    if (!bRegistered)
        return false;

    if (!FocusInputTarget(Target))
        return false;
    CapturedTarget = &Target;
    bCaptureReleaseRequested = false;
    return true;
}

void FSurfaceInputRouter::ReleasePointerCapture(ISurfaceInputTarget* Target)
{
    if (!Target || CapturedTarget == Target)
    {
        CapturedTarget = nullptr;
        bCaptureReleaseRequested = false;
    }
}

bool FSurfaceInputRouter::ConsumePointerCaptureReleaseRequest()
{
    const bool bRequested = bCaptureReleaseRequested;
    bCaptureReleaseRequested = false;
    return bRequested;
}

bool FSurfaceInputRouter::RouteSurfaceInput(
    const FApplicationEvent& Event,
    const FIntPoint& SurfacePoint,
    bool bPointerCaptured)
{
    return RouteSurfaceInput(
        Event,
        FVector2f(
            static_cast<float>(SurfacePoint.X),
            static_cast<float>(SurfacePoint.Y)),
        bPointerCaptured);
}

bool FSurfaceInputRouter::RouteSurfaceInput(
    const FApplicationEvent& Event,
    const FVector2f& SurfacePoint,
    bool bPointerCaptured)
{
    const FIntPoint Point = ToLogicalPoint(SurfacePoint);
    // Dispatch against a stable candidate snapshot. Callbacks may unregister
    // other targets; membership is revalidated before every dereference.
    const TArray<ISurfaceInputTarget*> Targets = InputTargets;
    auto GetLocalPoint = [&Point](const ISurfaceInputTarget& Target)
    {
        const FIntRect Rect = Target.GetInputRect();
        return FIntPoint(Point.X - Rect.Min.X, Point.Y - Rect.Min.Y);
    };
    auto FindModalTarget = [this, &Targets, &GetLocalPoint, &Event]() -> ISurfaceInputTarget*
    {
        for (int32_t Index = Targets.Num() - 1; Index >= 0; --Index)
        {
            ISurfaceInputTarget* Candidate = Targets[Index];
            if (Candidate && ContainsInputTarget(Candidate) && Candidate->IsInputTargetValid()
                && Candidate->GetInputPolicy(Event, GetLocalPoint(*Candidate))
                    == ESurfaceInputPolicy::Modal)
            {
                return Candidate;
            }
        }
        return nullptr;
    };

    const bool bFocusLost =
        Event.Type == EApplicationEventType::WindowFocusChanged && !Event.bFocused;
    if (bFocusLost)
    {
        ISurfaceInputTarget* ModalTarget = FindModalTarget();
        UpdateModalFocus(ModalTarget);
        if (HoveredTarget && HoveredTarget != FocusedTarget
            && HoveredTarget != ModalTarget && HoveredTarget->IsInputTargetValid())
            HoveredTarget->OnSurfaceInput(Event, FIntPoint());
        if (FocusedTarget && FocusedTarget != ModalTarget
            && FocusedTarget->IsInputTargetValid())
            FocusedTarget->OnSurfaceInput(Event, FIntPoint());
        if (ModalTarget && ContainsInputTarget(ModalTarget))
            ModalTarget->OnSurfaceInput(Event, FIntPoint());
        SetHoveredTarget(nullptr);
        // Preserve target focus across window deactivation. The target receives
        // the focus-loss event and can clear transient input, but should regain
        // keyboard ownership when the native window is activated again.
        CapturedTarget = nullptr;
        bCaptureReleaseRequested = false;
        return true;
    }

    if (Event.Type == EApplicationEventType::WindowFocusChanged && Event.bFocused)
    {
        ISurfaceInputTarget* ModalTarget = FindModalTarget();
        UpdateModalFocus(ModalTarget);
        ISurfaceInputTarget* Target = ModalTarget ? ModalTarget : FocusedTarget;
        if (Target && Target->IsInputTargetValid())
            Target->OnSurfaceInput(Event, FIntPoint());
        return true;
    }

    // Target capture is explicit Surface state. Native relative mode can
    // establish a default owner, but losing that mode does not silently revoke
    // a target's capture; SurfaceWindow releases it explicitly.
    if (bPointerCaptured && !CapturedTarget && !bCaptureReleaseRequested)
        CapturedTarget = FocusedTarget;

    const bool bKeyboardEvent = Event.IsKeyboard()
        || Event.Type == EApplicationEventType::TextInput
        || Event.Type == EApplicationEventType::TextEditing;

    // Modal targets supersede native capture. Surface requests the window to
    // leave relative-mouse mode after this event has been delivered to the modal.
    ISurfaceInputTarget* ModalTarget = FindModalTarget();
    UpdateModalFocus(ModalTarget);
    if (ModalTarget && CapturedTarget && CapturedTarget != ModalTarget)
    {
        CapturedTarget = nullptr;
        bCaptureReleaseRequested = true;
    }

    // Native capture owns the entire input stream, including keyboard/text,
    // until release, unless a modal target supersedes it.
    if (CapturedTarget && (Event.IsMouse() || bKeyboardEvent))
    {
        if (!CapturedTarget->IsInputTargetValid())
        {
            CapturedTarget = nullptr;
            bCaptureReleaseRequested = true;
        }
        else
        {
            const FIntPoint LocalPoint = GetLocalPoint(*CapturedTarget);
            CapturedTarget->OnSurfaceInput(Event, LocalPoint);
            if (Event.Type == EApplicationEventType::MouseLeft)
                SetHoveredTarget(nullptr);
            return true;
        }
    }

    if (bKeyboardEvent)
    {
        if (!ModalTarget)
        {
            for (int32_t Index = Targets.Num() - 1; Index >= 0; --Index)
            {
                ISurfaceInputTarget* Candidate = Targets[Index];
                if (Candidate && ContainsInputTarget(Candidate) && Candidate->IsInputTargetValid()
                    && Candidate->HasInputKeyboardFocus())
                {
                    SetFocusedTarget(Candidate);
                    break;
                }
            }
        }
        ISurfaceInputTarget* Target = ModalTarget ? ModalTarget : FocusedTarget;
        if (!Target || !Target->IsInputTargetValid())
            return false;

        const FIntPoint LocalPoint = GetLocalPoint(*Target);
        const ESurfaceInputPolicy Policy = Target->GetInputPolicy(Event, LocalPoint);
        if (Policy == ESurfaceInputPolicy::PassThrough)
        {
            if (Target == FocusedTarget)
                SetFocusedTarget(nullptr);
            return false;
        }
        if (Policy == ESurfaceInputPolicy::Block)
            return true;

        if (ModalTarget)
        {
            SetFocusedTarget(ModalTarget);
            if (!ContainsInputTarget(ModalTarget))
                return true;
        }
        const bool bHandled = Target->OnSurfaceInput(Event, LocalPoint);
        return Policy != ESurfaceInputPolicy::Observe || bHandled;
    }

    if (!Event.IsMouse())
        return false;

    if (Event.Type == EApplicationEventType::MouseLeft)
    {
        ISurfaceInputTarget* LeaveTarget = ModalTarget ? ModalTarget : HoveredTarget;
        if (LeaveTarget && ContainsInputTarget(LeaveTarget) && LeaveTarget->IsInputTargetValid())
            LeaveTarget->OnSurfaceInput(Event, GetLocalPoint(*LeaveTarget));
        SetHoveredTarget(nullptr);
        return LeaveTarget != nullptr;
    }

    bool bRouted = false;
    for (int32_t Index = Targets.Num() - 1; Index >= 0; --Index)
    {
        ISurfaceInputTarget* Target = Targets[Index];
        if (!Target || !ContainsInputTarget(Target) || !Target->IsInputTargetValid())
            continue;

        const FIntRect Rect = Target->GetInputRect();
        const FIntPoint LocalPoint = GetLocalPoint(*Target);
        const ESurfaceInputPolicy Policy = Target->GetInputPolicy(Event, LocalPoint);
        const bool bInside = Rect.Contains(Point);
        if (Policy != ESurfaceInputPolicy::Modal && !bInside)
            continue;
        if (Policy == ESurfaceInputPolicy::PassThrough)
            continue;
        if (Policy == ESurfaceInputPolicy::Block)
        {
            if (Event.Type == EApplicationEventType::MouseButtonDown)
                SetFocusedTarget(nullptr);
            return true;
        }

        if (Event.Type == EApplicationEventType::MouseButtonDown)
            SetFocusedTarget(Target);
        if (!ContainsInputTarget(Target))
            continue;

        if (Policy == ESurfaceInputPolicy::Handle || Policy == ESurfaceInputPolicy::Modal)
        {
            SetHoveredTarget(Target);
            if (ContainsInputTarget(Target))
                Target->OnSurfaceInput(Event, LocalPoint);
            bRouted = true;
            break;
        }

        Target->OnSurfaceInput(Event, LocalPoint);
        if (!ContainsInputTarget(Target))
            continue;

        // Observe targets refresh their own hit-test state (for example RmlUI
        // updates hover from the current pointer position). Their return value
        // only reports that the event was processed, not that they own it.
        // Re-query policy after dispatch so empty UI space can pass through
        // while actual controls claim the event.
        const ESurfaceInputPolicy UpdatedPolicy = Target->GetInputPolicy(Event, LocalPoint);
        if (UpdatedPolicy == ESurfaceInputPolicy::Handle
            || UpdatedPolicy == ESurfaceInputPolicy::Block
            || UpdatedPolicy == ESurfaceInputPolicy::Modal)
        {
            SetHoveredTarget(Target);
            bRouted = true;
            break;
        }
        // Observe targets receive the event to refresh hover/gesture state, then
        // allow lower targets to handle it when they decline ownership.
    }

    if (!bRouted)
    {
        SetHoveredTarget(nullptr);
        if (Event.Type == EApplicationEventType::MouseButtonDown)
            SetFocusedTarget(nullptr);
    }

    return bRouted;
}

void FSurfaceInputRouter::SetCoordinateSpace(
    const FSurfaceCoordinateSpace& InCoordinateSpace)
{
    CoordinateSpace = InCoordinateSpace;
}

