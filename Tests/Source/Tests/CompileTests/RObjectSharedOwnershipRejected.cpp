#include "Object/Object.h"
#include "Templates/SmartPointer.h"

// This type is complete and derives from RObject, so the ownership entry point
// must see the specialization supplied by Object.h and reject shared ownership.
class FCompileTimeRObject final : public RObject
{
};

TSharedPtr<FCompileTimeRObject> MakeForbiddenSharedOwner()
{
    return TSharedPtr<FCompileTimeRObject>(
        static_cast<FCompileTimeRObject*>(nullptr));
}
