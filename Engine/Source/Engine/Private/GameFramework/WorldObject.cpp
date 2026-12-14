#include "GameFramework/WorldObject.h"
#include "GameFramework/World.h"

RWorld* WObject::GetWorld() const
{
    return GetTypedOuter<RWorld>();
}
