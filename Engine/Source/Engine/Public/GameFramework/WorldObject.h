#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "Containers/Array.h"
#include "WorldObject.generated.h"

class RWorld;
class WComponent;
class WSceneComponent;

RCLASS()
class Engine_API WObject : public RObject
{
    GENERATED()

public:
    WObject();

    virtual RWorld* GetWorld() const;
    void Serialize(FArchive& Ar) override;
    virtual bool IsWorldPersistent() const { return true; }
    WSceneComponent* GetRootComponent() const { return RootComponent; }
    const TArray<WComponent*>& GetComponents() const { return Components; }

    template <typename TComponent>
    TComponent* CreateComponent();

    virtual void BeginPlay();
    virtual void EndPlay(RWorld* EndingWorld) { (void)EndingWorld; }
    virtual void Tick(float DeltaTime);
    bool HasBegunPlayInCurrentWorld() const;

    void PostConstruct() override;

protected:
    bool CanChangeOuterHierarchy(
        RObject* ChangedAncestor,
        RObject* PreviousOuter,
        RObject* NewOuter) const final;

    // Engine-managed lifecycle entry point. It calls the virtual EndPlay callback
    // and recursively ends the currently begun WObject subtree exactly once.
    void EndPlayHierarchy(RWorld* EndingWorld);

    void BeginDestroy() override;
    void OnOuterChanged(RObject* PreviousOuter, RObject* NewOuter) override;
    void OnOuterHierarchyChanged(
        RObject* ChangedAncestor,
        RObject* PreviousOuter,
        RObject* NewOuter) override;

private:
    friend class RWorld;
    friend class WSceneComponent;
    friend class WComponent;
    void RegisterComponent(WComponent* Component);
    void UnregisterComponent(WComponent* Component);
    void ClearRootComponent(WSceneComponent* Component)
    {
        if (RootComponent == Component)
            RootComponent = nullptr;
    }

    void RefreshWorldObjectRegistration();

    // The root is a named default subobject. Dynamic components are tracked separately
    // so object-graph serialization discovers every component without serializing
    // arbitrary transient Outer children.
    RPROPERTY()
    WSceneComponent* RootComponent = nullptr;

    RPROPERTY()
    TArray<WComponent*> Components;

    // Reused by BeginPlay/Tick to snapshot nested WObject IDs through plain RObject
    // ownership intermediaries without allocating a temporary array every frame.
    TArray<uint64_t> ChildObjectSnapshot;
    uint64_t RegisteredWorldId = 0;
    uint64_t BegunPlayWorldId = 0;
    uint64_t PlayLifecycleSerial = 0;
    bool bHasBegunPlay = false;
};

