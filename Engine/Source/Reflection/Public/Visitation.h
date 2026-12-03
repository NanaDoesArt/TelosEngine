#pragma once
#include "ReflectionAPI.h"
#include "Containers/String.h"
#include "PropertyInfo.h"
#include "TypeInfo.h"

class RObject;

// Called for every engine-object reference found while visiting a reflected type. The
// visitor owns what a reference means: cleanup decisions, module-lifetime diagnostics, or
// (later) a garbage collector. The metadata only reports the reference; it never interprets it.
//
// Property describes the reference slot: its name, whether it can be written, and the source
// tokens that named the member. There is no member type to pass: the slot's declared type is
// a pointer, and the type of the referenced value is a runtime property of that value.
using FEngineReferenceVisitor = void (*)(RObject* Object, const FPropertyInfo& Property);

namespace ReflectionVisitation
{
    // Visits engine-object references reachable from a value of a reflected type and counts
    // them through a caller-supplied visitor.
    //
    // Value points at a value of Type (an RObject for an object type, a member value for a
    // struct). A reference is followed only when the property says so: its metadata is flagged
    // EPropertyReference::EngineObject and carries the accessor that reads the member. The
    // member's kind is not consulted for this, so a Class-kind member held by value is an
    // ordinary value, and a reference stored in a plain struct is still followed.
    //
    // A null reference counts as one visit and is handed to the visitor as nullptr: the slot
    // exists even when nothing is stored in it. Struct and Class members held by value compose:
    // the walk descends into the member value with its own metadata, so nested structures are
    // traversed depth-first without the caller having to know the shape by hand.
    //
    // Member types that have not been registered yet (unresolved properties), primitive and
    // enum members produce no visits. Arrays of reflected structs/classes are traversed element
    // by element; unresolved array element types are reported by CountUnresolvedProperties().
    //
    // The visitor is optional, matching the optional-operation discipline of the rest of the
    // reflection layer. A null visitor makes the walk a counting-only pass.
    Reflection_API int32_t VisitEngineReferences(const FTypeInfo& Type, void* Value, FEngineReferenceVisitor Visitor);
}