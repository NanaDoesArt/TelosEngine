#include "GameObject.h"

float WGameObject::GetNumber()
{
    return static_cast<float>(number);
}

WGameObject* WGameObject::GetOwner(TFunction<bool(WGameObject*)> Predicate)
{
    for (RObject* Outer = GetOuter(); Outer; Outer = Outer->GetOuter())
    {
        WGameObject* Candidate = Cast<WGameObject>(Outer);
        if (Candidate && (!Predicate || Predicate(Candidate)))
        {
            return Candidate;
        }
    }

    return nullptr;
}
