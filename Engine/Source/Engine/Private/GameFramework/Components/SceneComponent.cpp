#include "GameFramework/Components/SceneComponent.h"

#include "Async/ThreadContext.h"
#include "Object/Object.h"
#include "Serialization.h"

#include <cmath>

namespace
{
    FVector3f InverseTransformPosition(
        const FVector3f& Position,
        const FTransform3f& Transform)
    {
        const FVector3f Delta = Position - Transform.Translation;
        const FVector3f AxisX = FVector3f::RotateVector(
            FVector3f(1.0f, 0.0f, 0.0f), Transform.Rotation);
        const FVector3f AxisY = FVector3f::RotateVector(
            FVector3f(0.0f, 1.0f, 0.0f), Transform.Rotation);
        const FVector3f AxisZ = FVector3f::RotateVector(
            FVector3f(0.0f, 0.0f, 1.0f), Transform.Rotation);

        // FTransform3f stores rotation and scale separately. Inverse-rotate first,
        // then divide by the parent scale (a zero scale axis has no inverse).
        const FVector3f LocalRotated(
            FVector3f::DotProduct(Delta, AxisX),
            FVector3f::DotProduct(Delta, AxisY),
            FVector3f::DotProduct(Delta, AxisZ));

        return FVector3f(
            std::abs(Transform.Scale.X) > 1.0e-8f ? LocalRotated.X / Transform.Scale.X : 0.0f,
            std::abs(Transform.Scale.Y) > 1.0e-8f ? LocalRotated.Y / Transform.Scale.Y : 0.0f,
            std::abs(Transform.Scale.Z) > 1.0e-8f ? LocalRotated.Z / Transform.Scale.Z : 0.0f);
    }

    FVector3f DivideScale(const FVector3f& Value, const FVector3f& Scale)
    {
        return FVector3f(
            std::abs(Scale.X) > 1.0e-8f ? Value.X / Scale.X : 0.0f,
            std::abs(Scale.Y) > 1.0e-8f ? Value.Y / Scale.Y : 0.0f,
            std::abs(Scale.Z) > 1.0e-8f ? Value.Z / Scale.Z : 0.0f);
    }
}

void WSceneComponent::Serialize(FArchive& Ar)
{
    WComponent::Serialize(Ar);

    Ar << RelativeTransform.Translation.X;
    Ar << RelativeTransform.Translation.Y;
    Ar << RelativeTransform.Translation.Z;
    Ar << RelativeTransform.Rotation.Pitch;
    Ar << RelativeTransform.Rotation.Yaw;
    Ar << RelativeTransform.Rotation.Roll;
    Ar << RelativeTransform.Scale.X;
    Ar << RelativeTransform.Scale.Y;
    Ar << RelativeTransform.Scale.Z;
    if (Ar.IsLoading())
        ComponentTransform = RelativeTransform;
}

WSceneComponent* WSceneComponent::GetAttachParent() const
{
    return AttachParent;
}

void WSceneComponent::OnComponentPostConstruct()
{
    WComponent::OnComponentPostConstruct();

    WObject* Owner = GetOwner();
    WSceneComponent* Root = Owner ? Owner->GetRootComponent() : nullptr;
    if (Root && Root != this && !GetAttachParent())
        AttachToComponent(Root, false);
}

bool WSceneComponent::AttachToComponent(
    WSceneComponent* Parent,
    bool bKeepWorldTransform)
{
    FThreadContext::CheckGameThread("WSceneComponent::AttachToComponent");
    if (!Parent)
    {
        DetachFromComponent(bKeepWorldTransform);
        return true;
    }

    if (Parent == this || Parent->GetWorld() != GetWorld())
        return false;

    for (WSceneComponent* Ancestor = Parent; Ancestor; Ancestor = Ancestor->GetAttachParent())
        if (Ancestor == this)
            return false;

    if (AttachParent == Parent)
        return true;

    const FTransform3f PreviousWorldTransform = GetComponentTransform();
    if (WSceneComponent* PreviousParent = GetAttachParent())
        PreviousParent->RemoveAttachedChild(GetUniqueID());

    AttachParent = Parent;
    if (!Parent->AttachedChildIds.Contains(GetUniqueID()))
        Parent->AttachedChildIds.Add(GetUniqueID());

    if (bKeepWorldTransform)
        SetWorldTransform(PreviousWorldTransform);
    else
        UpdateComponentToWorld();

    return true;
}

void WSceneComponent::DetachFromComponent(bool bKeepWorldTransform)
{
    FThreadContext::CheckGameThread("WSceneComponent::DetachFromComponent");
    if (!AttachParent)
        return;

    const FTransform3f PreviousWorldTransform = GetComponentTransform();
    if (WSceneComponent* Parent = GetAttachParent())
        Parent->RemoveAttachedChild(GetUniqueID());

    AttachParent = nullptr;
    if (bKeepWorldTransform)
        RelativeTransform = PreviousWorldTransform;
    UpdateComponentToWorld();
}

void WSceneComponent::SetRelativeTransform(const FTransform3f& Transform)
{
    FThreadContext::CheckGameThread("WSceneComponent::SetRelativeTransform");
    RelativeTransform = Transform;
    UpdateComponentToWorld();
}

void WSceneComponent::SetRelativeLocation(const FVector3f& Location)
{
    FThreadContext::CheckGameThread("WSceneComponent::SetRelativeLocation");
    RelativeTransform.Translation = Location;
    UpdateComponentToWorld();
}

void WSceneComponent::SetRelativeRotation(const FRotator3f& Rotation)
{
    FThreadContext::CheckGameThread("WSceneComponent::SetRelativeRotation");
    RelativeTransform.Rotation = Rotation;
    UpdateComponentToWorld();
}

void WSceneComponent::SetRelativeScale(const FVector3f& Scale)
{
    FThreadContext::CheckGameThread("WSceneComponent::SetRelativeScale");
    RelativeTransform.Scale = Scale;
    UpdateComponentToWorld();
}

void WSceneComponent::SetWorldTransform(const FTransform3f& Transform)
{
    FThreadContext::CheckGameThread("WSceneComponent::SetWorldTransform");
    if (WSceneComponent* Parent = GetAttachParent())
    {
        const FTransform3f& ParentTransform = Parent->GetComponentTransform();
        RelativeTransform.Translation = InverseTransformPosition(
            Transform.Translation, ParentTransform);
        RelativeTransform.Rotation = FRotator3f::Compose(
            Transform.Rotation, ParentTransform.Rotation.GetInverse());
        RelativeTransform.Scale = DivideScale(Transform.Scale, ParentTransform.Scale);
    }
    else
    {
        RelativeTransform = Transform;
    }

    UpdateComponentToWorld();
}

void WSceneComponent::SetWorldLocation(const FVector3f& Location)
{
    FThreadContext::CheckGameThread("WSceneComponent::SetWorldLocation");
    FTransform3f Transform = GetComponentTransform();
    Transform.Translation = Location;
    SetWorldTransform(Transform);
}

void WSceneComponent::SetWorldRotation(const FRotator3f& Rotation)
{
    FThreadContext::CheckGameThread("WSceneComponent::SetWorldRotation");
    FTransform3f Transform = GetComponentTransform();
    Transform.Rotation = Rotation;
    SetWorldTransform(Transform);
}

void WSceneComponent::UpdateComponentToWorld()
{
    WSceneComponent* Parent = GetAttachParent();
    if (Parent)
    {
        const FTransform3f& ParentTransform = Parent->GetComponentTransform();
        ComponentTransform.Translation =
            ParentTransform.TransformPosition(RelativeTransform.Translation);
        ComponentTransform.Rotation = FRotator3f::Compose(
            RelativeTransform.Rotation, ParentTransform.Rotation);
        ComponentTransform.Scale = FVector3f(
            RelativeTransform.Scale.X * ParentTransform.Scale.X,
            RelativeTransform.Scale.Y * ParentTransform.Scale.Y,
            RelativeTransform.Scale.Z * ParentTransform.Scale.Z);
    }
    else
    {
        AttachParent = nullptr;
        ComponentTransform = RelativeTransform;
    }

    OnTransformUpdated();

    for (int32_t Index = 0; Index < AttachedChildIds.Num();)
    {
        const uint64_t ChildId = AttachedChildIds[Index];
        WSceneComponent* Child = Cast<WSceneComponent>(
            FObjectRegistry::Get().FindInstance(ChildId));
        if (!Child || Child->AttachParent != this)
        {
            AttachedChildIds.RemoveAtSwap(Index);
            continue;
        }

        // Attachment relationships are World-local. Never propagate a transform
        // through a stale link that crosses a World boundary.
        if (Child->GetWorld() != GetWorld())
        {
            Child->DetachFromComponent(true);
            continue;
        }

        Child->UpdateComponentToWorld();
        ++Index;
    }
}

void WSceneComponent::RemoveAttachedChild(uint64_t ChildId)
{
    for (int32_t Index = AttachedChildIds.Num() - 1; Index >= 0; --Index)
        if (AttachedChildIds[Index] == ChildId)
            AttachedChildIds.RemoveAtSwap(Index);
}

void WSceneComponent::BeginDestroy()
{
    FThreadContext::CheckGameThread("WSceneComponent::BeginDestroy");

    if (WObject* Owner = GetOwner())
        Owner->ClearRootComponent(this);

    DetachFromComponent(true);

    const TArray<uint64_t> ChildSnapshot = AttachedChildIds;
    for (uint64_t ChildId : ChildSnapshot)
    {
        if (WSceneComponent* Child = Cast<WSceneComponent>(
                FObjectRegistry::Get().FindInstance(ChildId)))
        {
            if (Child->AttachParent == this)
                Child->DetachFromComponent(true);
        }
    }
    AttachedChildIds.Empty();

    WComponent::BeginDestroy();
}
void WSceneComponent::RefreshAttachmentAfterOuterChange()
{
    if (WSceneComponent* Parent = GetAttachParent())
    {
        if (Parent->GetWorld() != GetWorld())
        {
            DetachFromComponent(true);
            return;
        }
    }

    UpdateComponentToWorld();
}

void WSceneComponent::OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter)
{
    WComponent::OnOuterChanged(PreviousOuter, NewOuter);
    if (FObjectRegistry::Get().IsRegisteredInstance(this))
        RefreshAttachmentAfterOuterChange();
}

void WSceneComponent::OnOuterHierarchyChanged(
    RObject* ChangedAncestor,
    RObject* PreviousOuter,
    RObject* NewOuter)
{
    WComponent::OnOuterHierarchyChanged(ChangedAncestor, PreviousOuter, NewOuter);
    if (FObjectRegistry::Get().IsRegisteredInstance(this))
        RefreshAttachmentAfterOuterChange();
}


