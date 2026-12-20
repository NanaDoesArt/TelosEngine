#pragma once
#include "ReflectionAPI.h"
#include "Containers/String.h"
#include "TypeInfo.h"
#include "TypeInfoHandle.h"

namespace ReflectionInspection
{
    // Renders one reflected type as human-readable text for inspection consumers
    // (console dump, editor UI, debugger view). It is pure: it reads metadata and never
    // logs, so callers decide where the text goes and at what verbosity.
    //
    // The format is one line per type, one line per property and one line per function:
    //
    //     Type <Name> (module <Module>) kind <Kind> size <Size> alignment <Alignment>
    //       property <Name> -> type <MemberType> (<MemberKind>) read-only <true|false>
    //       function <Name>(<Parameters>) [const] -> <Return> invokable <true|false> [unresolved <N>]
    //
    // A parameter is spelled the way it is declared: '[const ]<Type>[*|&|&&]' followed by its
    // name when it has one, for example 'const FString& Prefix'. 'const' after the parameter
    // list marks a const member function. A void result is spelled 'void'.
    //
    // A property whose member type has not been registered yet reports <unresolved>, which
    // is what CountUnresolvedProperties() is for; inspection should not paper over it. A
    // function reports the same condition as a trailing 'unresolved <N>', where N counts the
    // parameter and return types that are named but not registered yet, matching
    // CountUnresolvedFunctionTypes(). 'invokable false' means the signature is described but
    // the invoker does not support it (FFunctionInfo::Invoke is null).
    Reflection_API FString Describe(const FTypeInfoHandle& Type);
}
