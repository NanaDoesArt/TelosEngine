#include "Templates/SmartPointer.h"

// An incomplete type may be named by a non-owning handle. In particular, destroying
// this handle must not instantiate the RObject ownership trait in this translation unit.
class FForwardDeclaredObject;

TSharedPtr<FForwardDeclaredObject> MakeIncompleteSharedHandle()
{
    return {};
}
