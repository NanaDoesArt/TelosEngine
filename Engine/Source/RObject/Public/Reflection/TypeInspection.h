#pragma once
#include "RObjectAPI.h"
#include "Containers/String.h"
#include "Reflection/TypeInfo.h"

namespace ReflectionInspection
{
    // Renders one reflected type as human-readable text for inspection consumers
    // (console dump, editor UI, debugger view). It is pure: it reads metadata and never
    // logs, so callers decide where the text goes and at what verbosity.
    //
    // The format is one line per type and one line per property:
    //
    //     Type <Name> (module <Module>) kind <Kind> size <Size> alignment <Alignment>
    //       property <Name> -> type <MemberType> (<MemberKind>) read-only <true|false>
    //
    // A property whose member type has not been registered yet reports <unresolved>, which
    // is what CountUnresolvedProperties() is for; inspection should not paper over it.
    RObject_API FString Describe(const FTypeInfo& Type);
}