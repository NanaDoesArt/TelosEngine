#include "Object/ObjectVisitation.h"

#include "Visitation.h"
#include "Object/Object.h"

namespace
{
    struct FForwardContext
    {
        FEngineReferenceVisitor Visitor;
    };

    void ForwardReference(void* Referenced, const FPropertyInfo& Property, void* RawContext)
    {
        auto* Context = static_cast<FForwardContext*>(RawContext);
        if (Context->Visitor)
        {
            Context->Visitor(static_cast<RObject*>(Referenced), Property);
        }
    }
}

int32_t ObjectVisitation::VisitEngineReferences(
    const FTypeInfo& Type,
    void* Value,
    FEngineReferenceVisitor Visitor)
{
    FForwardContext Context{ Visitor };
    return ReflectionVisitation::VisitReferenceProperties(
        Type,
        Value,
        &ForwardReference,
        &Context);
}

int32_t ObjectVisitation::VisitEngineReferences(
    const FTypeInfoHandle& OwnerType,
    void* Value,
    FEngineReferenceVisitor Visitor)
{
    if (!OwnerType)
        return 0;

    FForwardContext Context{ Visitor };
    return ReflectionVisitation::VisitReferenceProperties(
        OwnerType,
        Value,
        &ForwardReference,
        &Context);
}
