#include "GameFramework/WorldObject.h"
#include "GameFramework/World.h"

RWorld* WObject::GetWorld() const
{
    return GetTypedOuter<RWorld>();
}

void WObject::BeginPlay()
{
    TArray<uint64_t> ChildIDs;
    for (RObject* Child : GetChildren())
        ChildIDs.Add(Child->GetUniqueID());

    for (uint64_t ChildID : ChildIDs)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildID)))
            Child->BeginPlay();
}

void WObject::Tick(float DeltaTime)
{
    TArray<uint64_t> ChildIDs;
    for (RObject* Child : GetChildren())
        ChildIDs.Add(Child->GetUniqueID());

    for (uint64_t ChildID : ChildIDs)
        if (WObject* Child = Cast<WObject>(FObjectRegistry::Get().FindInstance(ChildID)))
            Child->Tick(DeltaTime);
}
