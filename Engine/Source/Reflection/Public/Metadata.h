#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"
#include <cstdint>
#include <initializer_list>

// One author-supplied metadata entry. An empty Value represents a flag:
//
//     Transient       -> Name="Transient", Value=""
//     Config=Game     -> Name="Config", Value="Game"
//
// Reflection preserves the key/value pair without assigning it engine-specific
// behavior. Consumers decide which keys they understand and how to interpret them.
struct FMetadataEntry
{
    FString Name;
    FString Value;
};

// Generic metadata attached to a reflected declaration. This is plain descriptor
// data: it does not create an object, participate in ownership, or imply persistence.
//
// Entries retain declaration order. Duplicate keys are rejected by Add() so lookup
// is unambiguous and consumers do not need to invent first-wins/last-wins rules.
struct FMetadata
{
    TArray<FMetadataEntry> Entries;

    bool Add(const char* Name, const char* Value = "")
    {
        if (!Name || !*Name || !Value || Find(Name))
            return false;

        Entries.Add(FMetadataEntry{ FString(Name), FString(Value) });
        return true;
    }

    bool Has(const char* Name) const
    {
        return Find(Name) != nullptr;
    }

    const FString* Find(const char* Name) const
    {
        if (!Name || !*Name)
            return nullptr;

        for (const FMetadataEntry& Entry : Entries)
            if (Entry.Name == Name)
                return &Entry.Value;

        return nullptr;
    }

    int32_t Num() const
    {
        return Entries.Num();
    }

    bool IsEmpty() const
    {
        return Entries.Num() == 0;
    }
};

inline FMetadata MakeMetadata(std::initializer_list<FMetadataEntry> Entries)
{
    FMetadata Metadata;
    for (const FMetadataEntry& Entry : Entries)
    {
        if (!Metadata.Add(Entry.Name.CStr(), Entry.Value.CStr()))
            return FMetadata{};
    }
    return Metadata;
}
