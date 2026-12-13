#pragma once

#include "RObjectAPI.h"
#include "PropertyInfo.h"
#include "TypeInfo.h"
#include "ReflectionRegistry.h"

class RObject;

// ==============================================================================
// Engine-object reference visitation
//
// The generic reflection walk in Visitation.h reports references as opaque void*. This is
// the object runtime's typed view: the pointer is the canonical RObject handle produced by
// the member accessor, so the callback can use RObject's operations. Nothing in the generic
// reflection module names RObject; this header is where that meaning lives.
//
// A reference points at the RObject subobject. When the visitor needs the complete object
// (for example, to run reflection accessors over the referent), it calls
// RObject::GetReflectionAddress(), which every RCLASS class overrides to return the
// most-derived address.
// ==============================================================================
using FEngineReferenceVisitor = void (*)(RObject* Object, const FPropertyInfo& Property);
using FEngineReferenceVisitorWithContext = void (*)(
    RObject* Object, const FPropertyInfo& Property, void* Context);

namespace ObjectVisitation
{
    // Visits engine-object references reachable from a value of a reflected type. The walk
    // is the generic one: structs and classes compose, arrays are traversed element by
    // element, and maps traverse both keys and values.
    //
    // A null reference counts as one visit and is handed to the visitor as nullptr. A null
    // visitor makes the walk a counting-only pass.
    RObject_API int32_t VisitEngineReferences(
        const FTypeInfo& Type,
        void* Value,
        FEngineReferenceVisitor Visitor);

    // Pins the declaring module while property accessors are traversed and callbacks run.
    RObject_API int32_t VisitEngineReferences(
        const FTypeInfoHandle& OwnerType,
        void* Value,
        FEngineReferenceVisitor Visitor);

    // Context-aware form for stateful/reentrant traversals. The context is forwarded
    // unchanged to every callback and is never retained after this call returns.
    RObject_API int32_t VisitEngineReferencesWithContext(
        const FTypeInfo& Type,
        void* Value,
        FEngineReferenceVisitorWithContext Visitor,
        void* Context);

    RObject_API int32_t VisitEngineReferencesWithContext(
        const FTypeInfoHandle& OwnerType,
        void* Value,
        FEngineReferenceVisitorWithContext Visitor,
        void* Context);
}
