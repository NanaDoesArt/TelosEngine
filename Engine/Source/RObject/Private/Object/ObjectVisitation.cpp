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
    const FTypeInfoHandle& OwnerType,
    void* Value,
    FEngineReferenceVisitorWithContext Visitor,
    void* UserContext,
    FEngineReferencePropertyFilter Filter,
    void* FilterContext)
{
    if (!OwnerType)
        return 0;

    FForwardContext Context{ nullptr, Visitor, UserContext };
    return ReflectionVisitation::VisitReferencePropertiesWithFilter(
        OwnerType,
        Value,
        &ForwardReference,
        &Context,
        Filter,
        FilterContext);
}

bool ObjectVisitation::VisitObjectEngineReferencesWithContext(
    RObject* Object,
    FEngineReferenceVisitorWithContext Visitor,
    void* UserContext,
    FEngineReferencePropertyFilter Filter,
    void* FilterContext)
{
    if (!Object)
        return false;

    const FClassInfo* CurrentClass = Object->GetClass();
    void* CurrentAddress = Object->GetReflectionAddress();
    if (!CurrentClass || !CurrentAddress)
        return false;

    try
    {
        while (CurrentClass)
        {
            const FTypeInfo* TypeInfo = CurrentClass->GetTypeInfo();
            if (!TypeInfo)
                return false;

            const FTypeInfoHandle OwnerType =
                FReflectionRegistry::Get().FindTypeHandle(TypeInfo->Name);
            if (!OwnerType)
                return false;

            VisitEngineReferencesWithContext(
                OwnerType, CurrentAddress, Visitor, UserContext, Filter, FilterContext);

            if (!CurrentClass->SuperClass)
                break;

            CurrentAddress = CurrentClass->GetSuperAddress(CurrentAddress);
            if (!CurrentAddress)
                return false;
            CurrentClass = CurrentClass->SuperClass;
        }
    }
    catch (...)
    {
        return false;
    }

    return true;
}
