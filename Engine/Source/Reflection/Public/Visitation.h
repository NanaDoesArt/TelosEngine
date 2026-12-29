#pragma once
#include "ReflectionAPI.h"
#include "Containers/String.h"
#include "PropertyInfo.h"
#include "TypeInfo.h"
#include "ReflectionRegistry.h"

// ==============================================================================
// Generic reference visitation
//
// Reflection describes value members and reference members without knowing what a
// reference points at. This walk is therefore type-erased: it reports each reference
// property's stored pointer as void* and lets the owning runtime interpret it. Reflection
// never names RObject; the object runtime supplies the typed wrapper in
// Object/ObjectVisitation.h.
//
// Property describes the reference slot: its name, whether it can be written, and the
// source tokens that named the member. There is no member type to pass: the slot's declared
// type is a pointer, and the type of the referenced value is a runtime property of that value.
// ==============================================================================
using FReferenceVisitor = void (*)(void* Referenced, const FPropertyInfo& Property, void* Context);
using FReferencePropertyFilter = bool (*)(const FPropertyInfo& Property, void* Context);

namespace ReflectionVisitation
{
    // Visits reference properties reachable from a value of a reflected type and counts
    // them through a caller-supplied visitor. Context is passed through untouched.
    //
    // Value points at a value of Type (a member value for a struct). A reference is followed
    // only when the property says so: its metadata is flagged EPropertyReference::EngineObject
    // and carries the accessor that reads the member. The member's kind is not consulted for
    // this, so a Class-kind member held by value is an ordinary value, and a reference stored
    // in a plain struct is still followed.
    //
    // A null reference counts as one visit and is handed to the visitor as nullptr: the slot
    // exists even when nothing is stored in it. Struct and Class members held by value compose:
    // the walk descends into the member value with its own metadata, so nested structures are
    // traversed depth-first without the caller having to know the shape by hand.
    //
    // Member types that have not been registered yet (unresolved properties), primitive and
    // enum members produce no visits. Arrays of reflected structs/classes are traversed element
    // by element. Maps traverse both keys and values: a reference can be part of either, and
    // skipping keys silently missed references held by structured keys.
    //
    // The visitor is optional, matching the optional-operation discipline of the rest of the
    // reflection layer. A null visitor makes the walk a counting-only pass.
    // Lifetime-safe entry point: OwnerType pins the module containing the metadata
    // and its property accessors for the complete traversal.
    Reflection_API int32_t VisitReferenceProperties(
        const FTypeInfoHandle& OwnerType,
        void* Value,
        FReferenceVisitor Visitor,
        void* Context = nullptr);

    // Filter is evaluated before each property is traversed. Returning false prunes
    // the complete property subtree, including references nested in structs/containers.
    Reflection_API int32_t VisitReferencePropertiesWithFilter(
        const FTypeInfoHandle& OwnerType,
        void* Value,
        FReferenceVisitor Visitor,
        void* Context,
        FReferencePropertyFilter Filter,
        void* FilterContext = nullptr);
}
