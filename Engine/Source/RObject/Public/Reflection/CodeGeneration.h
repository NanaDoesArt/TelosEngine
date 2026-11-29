#pragma once
#include "RObjectAPI.h"
#include "Containers/String.h"
#include "Reflection/TypeInfo.h"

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
    // A type with no properties uses RREFLECT_TYPE_WITH_KIND instead.
    //
    // The descriptor must carry the source tokens captured by the registration macros. A
    // descriptor built by hand has none, and the generator returns an empty string rather
    // than emitting text that names no C++ type. The same refusal applies per property: one
    // property without tokens makes the whole declaration unsound, so nothing is emitted.
    //
    // The emitted tokens are exactly the ones the original registration site wrote. A type
    // declared at namespace scope therefore produces a snippet that is valid on its own; a
    // function-local type produces the token that was valid inside that function, which is
    // where the original registration lived.
    //
    // Pure: reads metadata and returns text. The only side effect is a warning log when the
    // descriptor cannot be emitted, so a caller can tell a refusal from an empty type.
    RObject_API FString EmitRegistration(const FTypeInfo& Type);
}