#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/Component.h"
#include "Math/Math.h"

#include "SceneComponent.generated.h"

// A spatial component. Its Outer remains the owning WObject; AttachParent is a
// separate, non-owning relationship used only to compose transforms.
RCLASS()
class Engine_API WSceneComponent : public WComponent
{
    GENERATED()

public:
    WSceneComponent() = default;
    void Serialize(FArchive& Ar) override;
    explicit WSceneComponent(const FTransform3f& InitialTransform)
        : RelativeTransform(InitialTransform), ComponentTransform(InitialTransform) {}

    bool AttachToComponent(WSceneComponent* Parent, bool bKeepWorldTransform = true);
    void DetachFromComponent(bool bKeepWorldTransform = true);
    WSceneComponent* GetAttachParent() const;

    const FTransform3f& GetRelativeTransform() const { return RelativeTransform; }
    const FTransform3f& GetComponentTransform() const { return ComponentTransform; }
    const FTransform3f& GetWorldTransform() const { return ComponentTransform; }

    void SetRelativeTransform(const FTransform3f& Transform);
    void SetRelativeLocation(const FVector3f& Location);
    void SetRelativeRotation(const FRotator3f& Rotation);
    void SetRelativeScale(const FVector3f& Scale);

    const FVector3f& GetRelativeLocation() const { return RelativeTransform.Translation; }
    const FRotator3f& GetRelativeRotation() const { return RelativeTransform.Rotation; }
    const FVector3f& GetRelativeScale() const { return RelativeTransform.Scale; }

    void SetWorldTransform(const FTransform3f& Transform);
    void SetWorldLocation(const FVector3f& Location);
    void SetWorldRotation(const FRotator3f& Rotation);

    const FVector3f& GetWorldLocation() const { return ComponentTransform.Translation; }
    const FRotator3f& GetWorldRotation() const { return ComponentTransform.Rotation; }

protected:
    void OnComponentPostConstruct() override;
    void BeginDestroy() override;
    void OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter) override;
    void OnOuterHierarchyChanged(
        RObject* ChangedAncestor,
        RObject* PreviousOuter,
        RObject* NewOuter) override;
    virtual void OnTransformUpdated() {}

private:
    friend class WObject;
    friend class RWorld;

    void UpdateComponentToWorld();
    void RemoveAttachedChild(uint64_t ChildId);
    void RefreshAttachmentAfterOuterChange();

    FTransform3f RelativeTransform;
    FTransform3f ComponentTransform;

    // Parent identity is persistent; child IDs are a derived traversal cache.
    RPROPERTY()
    WSceneComponent* AttachParent = nullptr;
    TArray<uint64_t> AttachedChildIds;
};
