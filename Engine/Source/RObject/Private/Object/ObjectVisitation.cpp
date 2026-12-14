#include "Object/ObjectVisitation.h"

#include "Visitation.h"
#include "Object/Object.h"

namespace
{
    struct FForwardContext
    {
        FEngineReferenceVisitor Visitor = nullptr;
        FEngineReferenceVisitorWithContext ContextVisitor = nullptr;
        void* UserContext = nullptr;
    };

    void ForwardReference(void* Referenced, const FPropertyInfo& Property, void* RawContext)
    {
        auto* Context = static_cast<FForwardContext*>(RawContext);
        if (Context->Visitor)
            Context->Visitor(static_cast<RObject*>(Referenced), Property);
        else if (Context->ContextVisitor)
            Context->ContextVisitor(static_cast<RObject*>(Referenced), Property, Context->UserContext);
    }
}

int32_t ObjectVisitation::VisitEngineReferences(
    const FTypeInfo& Type,
    void* Value,
    FEngineReferenceVisitor Visitor)
{
    FForwardContext Context{ Visitor, nullptr, nullptr };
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

    FForwardContext Context{ Visitor, nullptr, nullptr };
    return ReflectionVisitation::VisitReferenceProperties(
        OwnerType,
        Value,
        &ForwardReference,
        &Context);
}

int32_t ObjectVisitation::VisitEngineReferencesWithContext(
    const FTypeInfo& Type,
    void* Value,
    FEngineReferenceVisitorWithContext Visitor,
    void* UserContext)
{
    FForwardContext Context{ nullptr, Visitor, UserContext };
    return ReflectionVisitation::VisitReferenceProperties(
        Type,
        Value,
        &ForwardReference,
        &Context);
}

int32_t ObjectVisitation::VisitEngineReferencesWithContext(
    const FTypeInfoHandle& OwnerType,
    void* Value,
    FEngineReferenceVisitorWithContext Visitor,
    void* UserContext)
{
    if (!OwnerType)
        return 0;

    FForwardContext Context{ nullptr, Visitor, UserContext };
    return ReflectionVisitation::VisitReferenceProperties(
        OwnerType,
        Value,
        &ForwardReference,
        &Context);
}
