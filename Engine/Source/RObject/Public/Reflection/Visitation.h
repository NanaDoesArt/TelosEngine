#pragma once
#include "RObjectAPI.h"
#include "Containers/String.h"
#include "Reflection/PropertyInfo.h"
#include "Reflection/TypeInfo.h"

class RObject;

// Called for every engine-object reference found while visiting a reflected type. The
// visitor owns what a reference means: cleanup decisions, module-lifetime diagnostics, or
// (later) a garbage collector. The metadata only reports the reference; it never interprets it.
using FEngineReferenceVisitor = void (*)(RObject* Object, const FPropertyInfo& Property, const FTypeInfo& MemberType);

namespace ReflectionVisitation
{
    // Visits engine-object references reachable from a value of a reflected type and counts
    // them through a caller-supplied visitor.
    //
    // Value points at a value of Type (an RObject for an object type, a member value for a
    // struct). Engine-object members (member metadata whose kind is Class) hand the pointed-to
    // object to the visitor and count as one visit. Struct members compose: the walk descends
    // into the member value with its own metadata, so nested structures are traversed depth-first
    // without the caller having to know the shape by hand.
    //
    // Member types that have not been registered yet (unresolved properties) and primitive or
    // enum members are not engine references and produce no visits. Array members are not
    // supported yet and produce no visits; CountUnresolvedProperties() reports them.
    //
    // The visitor is optional, matching the optional-operation discipline of the rest of the
    // reflection layer. A null visitor makes the walk a counting-only pass.
    RObject_API int32_t VisitEngineReferences(const FTypeInfo& Type, void* Value, FEngineReferenceVisitor Visitor);
}