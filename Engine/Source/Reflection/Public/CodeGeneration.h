#pragma once
#include "ReflectionAPI.h"
#include "Containers/String.h"
#include "TypeInfo.h"
#include "TypeInfoHandle.h"

namespace ReflectionCodegen
{
    // Emits the registration source for one reflected type, in the same macro form the
    // registration layer accepts:
    //
    //     RREFLECT_TYPE_WITH_PROPERTIES(
    //         FPlayerData,
    //         "Tests_Types",
    //         ETypeKind::Struct,
    //         RREFLECT_PROPERTY(FPlayerData, Health, "Health"),
    //         RREFLECT_PROPERTY(FPlayerData, Name, "Name")
    //     );
    //
    // A type with functions uses RREFLECT_TYPE_WITH_MEMBERS, which takes properties and
    // functions in one list (properties first, each list in registration order):
    //
    //     RREFLECT_TYPE_WITH_MEMBERS(
    //         FPlayer,
    //         "Tests_Types",
    //         ETypeKind::Struct,
    //         RREFLECT_PROPERTY(FPlayer, Health, "Health"),
    //         RREFLECT_PROPERTY_REF(FPlayer, Target, "Target"),
    //         RREFLECT_FUNCTION_PARAMETERS(FPlayer, ApplyDamage, "ApplyDamage", "Amount"),
    //         RREFLECT_FUNCTION(FPlayer, GetHealth, "ReadHealth"),
    //         RREFLECT_FUNCTION(FPlayer, Reset)
    //     );
    //
    // A function is emitted in the shortest form that reproduces it: RREFLECT_FUNCTION(T, F)
    // when its reflected name is the C++ identifier, RREFLECT_FUNCTION(T, F, "Name") when it is
    // renamed, and RREFLECT_FUNCTION_PARAMETERS(T, F, "Name", "P1", ...) when any parameter
    // carries a name. A property that names an engine object is emitted as
    // RREFLECT_PROPERTY_REF so the reference marking survives the round trip.
    //
    // A type with neither properties nor functions uses RREFLECT_TYPE_WITH_KIND instead.
    //
    // The descriptor must carry the source tokens captured by the registration macros. A
    // descriptor built by hand has none, and the generator returns an empty string rather
    // than emitting text that names no C++ type. The same refusal applies per member: one
    // property or function without tokens makes the whole declaration unsound, so nothing is
    // emitted.
    //
    // Overloads are refused too. Two functions that share one source identifier are an
    // overload set, and a descriptor does not record which overload each one is, so no
    // member-pointer expression could be emitted for them. Emitting RREFLECT_FUNCTION(T, F)
    // would produce source that does not compile, which is worse than producing nothing.
    //
    // The emitted tokens are exactly the ones the original registration site wrote. A type
    // declared at namespace scope therefore produces a snippet that is valid on its own; a
    // function-local type produces the token that was valid inside that function, which is
    // where the original registration lived.
    //
    // Pure: reads metadata and returns text. The only side effect is a warning log when the
    // descriptor cannot be emitted, so a caller can tell a refusal from an empty type.
    Reflection_API FString EmitRegistration(const FTypeInfoHandle& Type);
}
