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

        TArray<FApplicationEvent> PointerLeaveEvents;
        for (int32_t PointerIndex = NonMousePointers.Num() - 1;
            PointerIndex >= 0; --PointerIndex)
        {
            FNonMousePointerState& Pointer = NonMousePointers[PointerIndex];
            if (Pointer.CapturedTarget == &Target)
                Pointer.CapturedTarget = nullptr;
            if (Pointer.HoveredTarget == &Target)
            {
                FApplicationEvent LeaveEvent = Pointer.LastEvent;
                LeaveEvent.Type = EApplicationEventType::PointerLeave;
                Pointer.HoveredTarget = nullptr;
                ++Pointer.HoverChangeSerial;
                PointerLeaveEvents.Add(LeaveEvent);
            }
            if (!Pointer.CapturedTarget && !Pointer.HoveredTarget
                && Pointer.PressedButtons == 0)
            {
                NonMousePointers.RemoveAt(PointerIndex);
            }
        }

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

        for (const FApplicationEvent& LeaveEvent : PointerLeaveEvents)
            Target.OnSurfacePointerHoverChanged(LeaveEvent, false);
        return true;
    }
    return false;
}


FIntPoint FSurfaceInputRouter::ToLogicalPointFIntPoint FSurfaceInputRouter::ToLogicalPoint(const FVector2f& SurfacePoint) const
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

void FSurfaceInputRouter::SetPointerHoveredTarget(
    const FApplicationEvent& PointerEvent,
    ISurfaceInputTarget* Target)
{
    int32_t Index = FindNonMousePointerState(PointerEvent);
    if (Index < 0)
        return;
    uint64_t ChangeSerial = ++NonMousePointers[Index].HoverChangeSerial;
    if (NonMousePointers[Index].HoveredTarget == Target)
        return;

    ISurfaceInputTarget* Previous = NonMousePointers[Index].HoveredTarget;
    NonMousePointers[Index].HoveredTarget = nullptr;
    NonMousePointers[Index].LastEvent = PointerEvent;
    if (Previous)
        Previous->OnSurfacePointerHoverChanged(PointerEvent, false);

    Index = FindNonMousePointerState(PointerEvent);
    if (Index < 0 || NonMousePointers[Index].HoverChangeSerial != ChangeSerial)
        return;

    if (Target && ContainsInputTarget(Target) && Target->IsInputTargetValid())
    {
        NonMousePointers[Index].HoveredTarget = Target;
        NonMousePointers[Index].LastEvent = PointerEvent;
        Target->OnSurfacePointerHoverChanged(PointerEvent, true);
    }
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

int32_t FSurfaceInputRouter::FindNonMousePointerState(
    const FApplicationEvent& PointerEvent) const
{
    if (!PointerEvent.IsNonMousePointer())
        return -1;

    for (int32_t Index = 0; Index < NonMousePointers.Num(); ++Index)
    {
        const FNonMousePointerState& State = NonMousePointers[Index];
        if (State.Device == PointerEvent.PointerDevice
            && State.DeviceId == PointerEvent.PointerDeviceId
            && State.PointerId == PointerEvent.PointerId)
        {
            return Index;
        }
    }
    return -1;
}

int32_t FSurfaceInputRouter::FindOrAddNonMousePointerState(
    const FApplicationEvent& PointerEvent)
{
    int32_t Index = FindNonMousePointerState(PointerEvent);
    if (Index >= 0)
        return Index;

    FNonMousePointerState State;
    State.Device = PointerEvent.PointerDevice;
    State.DeviceId = PointerEvent.PointerDeviceId;
    State.PointerId = PointerEvent.PointerId;
    State.LastEvent = PointerEvent;
    NonMousePointers.Add(State);
    return NonMousePointers.Num() - 1;
}

ISurfaceInputTarget* FSurfaceInputRouter::GetCapturedInputTarget(
    const FApplicationEvent& PointerEvent) const
{
    const int32_t Index = FindNonMousePointerState(PointerEvent);
    return Index >= 0 ? NonMousePointers[Index].CapturedTarget : nullptr;
}

bool FSurfaceInputRouter::CapturePointer(
    const FApplicationEvent& PointerEvent,
    ISurfaceInputTarget& Target)
{
    if (!PointerEvent.IsNonMousePointer()
        || !ContainsInputTarget(&Target)
        || !Target.IsInputTargetValid()
        || !FocusInputTarget(Target))
    {
        return false;
    }

    const int32_t Index = FindOrAddNonMousePointerState(PointerEvent);
    NonMousePointers[Index].CapturedTarget = &Target;
    NonMousePointers[Index].LastEvent = PointerEvent;
    return true;
}

void FSurfaceInputRouter::ReleasePointerCapture(
    const FApplicationEvent& PointerEvent,
    ISurfaceInputTarget* Target)
{
    const int32_t Index = FindNonMousePointerState(PointerEvent);
    if (Index < 0)
        return;

    FNonMousePointerState& State = NonMousePointers[Index];
    if (!Target || State.CapturedTarget == Target)
        State.CapturedTarget = nullptr;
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

        // Non-mouse contacts are transient. A native focus-loss boundary cancels
        // every independent capture and hover without affecting keyboard focus.
        const TArray<FNonMousePointerState> PointerSnapshot = NonMousePointers;
        NonMousePointers.Empty();
        for (const FNonMousePointerState& Pointer : PointerSnapshot)
        {
            if (Pointer.HoveredTarget && ContainsInputTarget(Pointer.HoveredTarget))
            {
                FApplicationEvent LeaveEvent = Pointer.LastEvent;
                LeaveEvent.Type = EApplicationEventType::PointerLeave;
                Pointer.HoveredTarget->OnSurfacePointerHoverChanged(LeaveEvent, false);
            }
        }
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

    if (Event.IsNonMousePointer())
        return RouteNonMousePointer(Event, ToLogicalPoint(SurfacePoint));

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



bool FSurfaceInputRouter::RouteNonMousePointer(
    const FApplicationEvent& Event,
    const FIntPoint& Point)
{
    int32_t PointerIndex = FindOrAddNonMousePointerState(Event);
    NonMousePointers[PointerIndex].LastEvent = Event;

    const TArray<ISurfaceInputTarget*> Targets = InputTargets;
    auto GetLocalPoint = [&Point](const ISurfaceInputTarget& Target)
    {
        const FIntRect Rect = Target.GetInputRect();
        return FIntPoint(Point.X - Rect.Min.X, Point.Y - Rect.Min.Y);
    };

    ISurfaceInputTarget* ModalTarget = nullptr;
    for (int32_t Index = Targets.Num() - 1; Index >= 0; --Index)
    {
        ISurfaceInputTarget* Candidate = Targets[Index];
        if (Candidate && ContainsInputTarget(Candidate) && Candidate->IsInputTargetValid()
            && Candidate->GetInputPolicy(Event, GetLocalPoint(*Candidate))
                == ESurfaceInputPolicy::Modal)
        {
            ModalTarget = Candidate;
            break;
        }
    }
    UpdateModalFocus(ModalTarget);

    PointerIndex = FindNonMousePointerState(Event);
    if (PointerIndex < 0)
        return false;

    if (ModalTarget && NonMousePointers[PointerIndex].CapturedTarget != ModalTarget)
        NonMousePointers[PointerIndex].CapturedTarget = nullptr;

    if (Event.Type == EApplicationEventType::PointerButtonDown
        && Event.PointerButton < 64)
    {
        NonMousePointers[PointerIndex].PressedButtons |=
            (uint64_t(1) << Event.PointerButton);
    }

    const bool bCancelled = Event.Type == EApplicationEventType::PointerCancel;
    const bool bLeaving = Event.Type == EApplicationEventType::PointerLeave;
    if (bCancelled || bLeaving)
    {
        ISurfaceInputTarget* Recipient = ModalTarget
            ? ModalTarget
            : (NonMousePointers[PointerIndex].CapturedTarget
                ? NonMousePointers[PointerIndex].CapturedTarget
                : NonMousePointers[PointerIndex].HoveredTarget);
        const bool bHadRecipient = Recipient != nullptr;
        bool bHandled = false;
        if (Recipient && ContainsInputTarget(Recipient) && Recipient->IsInputTargetValid())
            bHandled = Recipient->OnSurfaceInput(Event, GetLocalPoint(*Recipient));

        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex >= 0 && bCancelled)
        {
            NonMousePointers[PointerIndex].CapturedTarget = nullptr;
            NonMousePointers[PointerIndex].PressedButtons = 0;
        }
        SetPointerHoveredTarget(Event, nullptr);

        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex >= 0)
        {
            const FNonMousePointerState& State = NonMousePointers[PointerIndex];
            if (!State.CapturedTarget && !State.HoveredTarget && State.PressedButtons == 0)
                NonMousePointers.RemoveAt(PointerIndex);
        }
        return bHandled || bHadRecipient;
    }

    PointerIndex = FindNonMousePointerState(Event);
    if (PointerIndex < 0)
        return false;

    ISurfaceInputTarget* Captured = NonMousePointers[PointerIndex].CapturedTarget;
    if (Captured && (!ContainsInputTarget(Captured) || !Captured->IsInputTargetValid()))
    {
        NonMousePointers[PointerIndex].CapturedTarget = nullptr;
        Captured = nullptr;
    }

    if (Captured)
    {
        SetPointerHoveredTarget(Event, Captured);

        // Hover callbacks may synchronously unregister the capture owner.
        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex < 0)
            return false;
        if (!ContainsInputTarget(Captured) || !Captured->IsInputTargetValid())
        {
            NonMousePointers[PointerIndex].CapturedTarget = nullptr;
            Captured = nullptr;
        }
    }

    if (Captured)
    {
        const FIntPoint LocalPoint = GetLocalPoint(*Captured);
        const bool bHandled = Captured->OnSurfaceInput(Event, LocalPoint);

        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex >= 0)
        {
            if (Event.Type == EApplicationEventType::PointerButtonUp
                && Event.PointerButton < 64)
            {
                NonMousePointers[PointerIndex].PressedButtons &=
                    ~(uint64_t(1) << Event.PointerButton);
            }

            if (NonMousePointers[PointerIndex].PressedButtons == 0
                && NonMousePointers[PointerIndex].CapturedTarget == Captured)
            {
                NonMousePointers[PointerIndex].CapturedTarget = nullptr;
                if (NonMousePointers[PointerIndex].Device == EPointerDeviceType::Touch)
                {
                    SetPointerHoveredTarget(Event, nullptr);
                    PointerIndex = FindNonMousePointerState(Event);
                    if (PointerIndex >= 0)
                        NonMousePointers.RemoveAt(PointerIndex);
                }
            }
        }
        return bHandled || Event.Type == EApplicationEventType::PointerMove
            || Event.Type == EApplicationEventType::PointerButtonDown
            || Event.Type == EApplicationEventType::PointerButtonUp;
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
            SetPointerHoveredTarget(Event, nullptr);
            if (Event.Type == EApplicationEventType::PointerButtonDown)
                SetFocusedTarget(nullptr);
            return true;
        }

        ESurfaceInputPolicy UpdatedPolicy = Policy;
        if (Policy == ESurfaceInputPolicy::Observe)
        {
            Target->OnSurfaceInput(Event, LocalPoint);
            if (!ContainsInputTarget(Target) || !Target->IsInputTargetValid())
                continue;
            UpdatedPolicy = Target->GetInputPolicy(Event, LocalPoint);
        }

        if (UpdatedPolicy == ESurfaceInputPolicy::Block)
        {
            SetPointerHoveredTarget(Event, nullptr);
            if (Event.Type == EApplicationEventType::PointerButtonDown)
                SetFocusedTarget(nullptr);
            return true;
        }

        const bool bOwnsPointer = UpdatedPolicy == ESurfaceInputPolicy::Handle
            || UpdatedPolicy == ESurfaceInputPolicy::Modal;
        if (!bOwnsPointer)
            continue;

        SetPointerHoveredTarget(Event, Target);
        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex < 0 || !ContainsInputTarget(Target) || !Target->IsInputTargetValid())
            return false;

        if (Event.Type == EApplicationEventType::PointerButtonDown)
            SetFocusedTarget(Target);
        if (!ContainsInputTarget(Target) || !Target->IsInputTargetValid())
            return true;

        if (Policy != ESurfaceInputPolicy::Observe)
            Target->OnSurfaceInput(Event, LocalPoint);

        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex >= 0 && Event.Type == EApplicationEventType::PointerButtonDown
            && ContainsInputTarget(Target) && Target->IsInputTargetValid())
        {
            NonMousePointers[PointerIndex].CapturedTarget = Target;
        }

        bRouted = true;
        break;
    }

    PointerIndex = FindNonMousePointerState(Event);
    if (PointerIndex >= 0 && Event.Type == EApplicationEventType::PointerButtonUp
        && Event.PointerButton < 64)
    {
        NonMousePointers[PointerIndex].PressedButtons &=
            ~(uint64_t(1) << Event.PointerButton);
    }

    if (!bRouted)
    {
        SetPointerHoveredTarget(Event, nullptr);
        if (Event.Type == EApplicationEventType::PointerButtonDown)
            SetFocusedTarget(nullptr);
    }

    PointerIndex = FindNonMousePointerState(Event);
    if (PointerIndex >= 0)
    {
        const FNonMousePointerState& State = NonMousePointers[PointerIndex];
        if (State.PressedButtons == 0 && !State.CapturedTarget
            && State.Device == EPointerDeviceType::Touch)
        {
            NonMousePointers.RemoveAt(PointerIndex);
        }
    }
    return bRouted;
}
};

    ISurfaceInputTarget* ModalTarget = nullptr;
    for (int32_t Index = Targets.Num() - 1; Index >= 0; --Index)
    {
        ISurfaceInputTarget* Candidate = Targets[Index];
        if (Candidate && ContainsInputTarget(Candidate) && Candidate->IsInputTargetValid()
            && Candidate->GetInputPolicy(Event, GetLocalPoint(*Candidate))
                == ESurfaceInputPolicy::Modal)
        {
            ModalTarget = Candidate;
            break;
        }
    }
    UpdateModalFocus(ModalTarget);

    PointerIndex = FindNonMousePointerState(Event);
    if (PointerIndex < 0)
        return false;

    FNonMousePointerState& PointerState = NonMousePointers[PointerIndex];
    if (ModalTarget && PointerState.CapturedTarget != ModalTarget)
        PointerState.CapturedTarget = nullptr;

    if (Event.Type == EApplicationEventType::PointerButtonDown
        && Event.PointerButton < 64)
    {
        PointerState.PressedButtons |= (uint64_t(1) << Event.PointerButton);
    }

    const bool bCancelled = Event.Type == EApplicationEventType::PointerCancel;
    const bool bLeaving = Event.Type == EApplicationEventType::PointerLeave;
    if (bCancelled || bLeaving)
    {
        ISurfaceInputTarget* Recipient = ModalTarget
            ? ModalTarget
            : (PointerState.CapturedTarget
                ? PointerState.CapturedTarget : PointerState.HoveredTarget);
        bool bHandled = false;
        if (Recipient && ContainsInputTarget(Recipient) && Recipient->IsInputTargetValid())
            bHandled = Recipient->OnSurfaceInput(Event, GetLocalPoint(*Recipient));

        if (bCancelled)
        {
            PointerIndex = FindNonMousePointerState(Event);
            if (PointerIndex >= 0)
            {
                NonMousePointers[PointerIndex].CapturedTarget = nullptr;
                NonMousePointers[PointerIndex].PressedButtons = 0;
            }
        }
        SetPointerHoveredTarget(Event, nullptr);

        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex >= 0)
        {
            const FNonMousePointerState& State = NonMousePointers[PointerIndex];
            if (!State.CapturedTarget && !State.HoveredTarget && State.PressedButtons == 0)
                NonMousePointers.RemoveAt(PointerIndex);
        }
        return bHandled || Recipient != nullptr;
    }

    PointerIndex = FindNonMousePointerState(Event);
    if (PointerIndex < 0)
        return false;
    ISurfaceInputTarget* Captured = NonMousePointers[PointerIndex].CapturedTarget;
    if (Captured && !ContainsInputTarget(Captured))
    {
        NonMousePointers[PointerIndex].CapturedTarget = nullptr;
        Captured = nullptr;
    }

    if (Captured && !Captured->IsInputTargetValid())
    {
        NonMousePointers[PointerIndex].CapturedTarget = nullptr;
        Captured = nullptr;
    }

    if (Captured)
    {
        SetPointerHoveredTarget(Event, Captured);
        const bool bHandled = Captured->OnSurfaceInput(Event, GetLocalPoint(*Captured));

        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex >= 0)
        {
            FNonMousePointerState& State = NonMousePointers[PointerIndex];
            if (Event.Type == EApplicationEventType::PointerButtonUp
                && Event.PointerButton < 64)
            {
                State.PressedButtons &= ~(uint64_t(1) << Event.PointerButton);
            }
            if (State.PressedButtons == 0 && State.CapturedTarget)
            {
                State.CapturedTarget = nullptr;
                if (State.Device == EPointerDeviceType::Touch)
                {
                    SetPointerHoveredTarget(Event, nullptr);
                    PointerIndex = FindNonMousePointerState(Event);
                    if (PointerIndex >= 0)
                        NonMousePointers.RemoveAt(PointerIndex);
                }
            }
        }
        return bHandled || Event.Type == EApplicationEventType::PointerMove
            || Event.Type == EApplicationEventType::PointerButtonDown
            || Event.Type == EApplicationEventType::PointerButtonUp;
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
            return true;

        SetPointerHoveredTarget(Event, Target);
        if (!ContainsInputTarget(Target))
            continue;

        if (Event.Type == EApplicationEventType::PointerButtonDown)
            SetFocusedTarget(Target);
        if (!ContainsInputTarget(Target))
            continue;

        const bool bHandled = Target->OnSurfaceInput(Event, LocalPoint);
        if (!ContainsInputTarget(Target))
            continue;

        ESurfaceInputPolicy UpdatedPolicy = Policy;
        if (Policy == ESurfaceInputPolicy::Observe)
            UpdatedPolicy = Target->GetInputPolicy(Event, LocalPoint);

        const bool bOwnsPointer = UpdatedPolicy == ESurfaceInputPolicy::Handle
            || UpdatedPolicy == ESurfaceInputPolicy::Modal;
        if (Event.Type == EApplicationEventType::PointerButtonDown
            && bOwnsPointer)
        {
            PointerIndex = FindNonMousePointerState(Event);
            if (PointerIndex >= 0)
                NonMousePointers[PointerIndex].CapturedTarget = Target;
        }

        bRouted = bOwnsPointer || bHandled;
        if (bRouted)
            break;
        if (Policy != ESurfaceInputPolicy::Observe)
            break;
    }

    if (Event.Type == EApplicationEventType::PointerButtonUp)
    {
        PointerIndex = FindNonMousePointerState(Event);
        if (PointerIndex >= 0 && Event.PointerButton < 64)
        {
            NonMousePointers[PointerIndex].PressedButtons &=
                ~(uint64_t(1) << Event.PointerButton);
        }
    }

    PointerIndex = FindNonMousePointerState(Event);
    if (PointerIndex >= 0)
    {
        const FNonMousePointerState& State = NonMousePointers[PointerIndex];
        if (State.PressedButtons == 0 && !State.CapturedTarget
            && State.Device == EPointerDeviceType::Touch)
        {
            SetPointerHoveredTarget(Event, nullptr);
            PointerIndex = FindNonMousePointerState(Event);
            if (PointerIndex >= 0)
                NonMousePointers.RemoveAt(PointerIndex);
        }
    }
    return bRouted;
}
