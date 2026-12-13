#include "GameObject.h"

REGISTER_MODULE_PACKAGE("/Game/Game")
REGISTER_OBJECT_CLASS(WGameObject)

float WGameObject::GetNumber()
{
}

WGameObject* WGameObject::GetOwner(TFunction<bool(WGameObject*)>)
{
}
