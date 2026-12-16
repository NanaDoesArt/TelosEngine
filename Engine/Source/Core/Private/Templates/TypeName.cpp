#include <mutex>
#include <string>

#include "Containers/Map.h"
#include "Containers/String.h"
#include "Templates/TypeName.h"

namespace
{
        // ==========================================================================
    // Compiler-derived type names (declared in Templates/TypeName.h)
    //
    // The authored name (#ClassName) cannot be the registry key: two IInteractable
    // interfaces in different namespaces are different types with the same authored
    // name, and a registry that treats them as one silently returns the wrong
    // subobject. The compiler's signature already contains the qualified name.
    // ==========================================================================
    std::string ExtractQualifiedTypeName(const char* Signature)
    {
        const std::string_view Text(Signature);
        std::string Name;

#if defined(_MSC_VER)
        // "const char *__cdecl QualifiedTypeName<struct Ns::Foo>(void)"
        const std::size_t Open = Text.find('<');
        const std::size_t Close = Text.rfind('>');
        if (Open == std::string_view::npos || Close == std::string_view::npos || Close <= Open)
        {
            return std::string(Signature);
        }
        Name.assign(Text.substr(Open + 1, Close - Open - 1));
#else
        // "const char* QualifiedTypeName() [with T = Ns::Foo]"
        const std::size_t Marker = Text.find("T = ");
        if (Marker == std::string_view::npos)
        {
            return std::string(Signature);
        }
        const std::size_t Begin = Marker + 4;
        const std::size_t End = Text.find_first_of("];", Begin);
        Name.assign(Text.substr(
            Begin,
            End == std::string_view::npos ? std::string_view::npos : End - Begin
        ));
#endif

        // MSVC includes the class-key in template arguments ("struct Ns::Foo").
        for (const char* Prefix : { "class ", "struct ", "enum ", "union " })
        {
            while (Name.starts_with(Prefix))
            {
                Name.erase(0, std::char_traits<char>::length(Prefix));
            }
        }

        // Anonymous namespaces have no name that is stable across translation units
        // (MSVC spells it `anonymous-namespace', GCC {anonymous}, Clang
        // (anonymous namespace)). Strip it so the remaining name is at least identical in
        // every TU, which is what lets a repeated registration of the same type be
        // recognized as the same class. Uniqueness cannot be recovered this way, which is
        // why TypeName.h documents anonymous-namespace types as test fixtures only.
        for (const char* Prefix : {
                 "`anonymous-namespace'::",
                 "`anonymous namespace'::",
                 "{anonymous}::",
                 "(anonymous namespace)::"
             })
        {
            for (std::size_t Pos = Name.find(Prefix); Pos != std::string::npos; Pos = Name.find(Prefix, Pos))
            {
                Name.erase(Pos, std::char_traits<char>::length(Prefix));
            }
        }

        if (Name.empty())
        {
            // Never hand the registry an empty key. A signature is ugly but unique.
            return std::string(Signature);
        }
        return Name;
    }

    // One string table for the whole process. Entries are only ever inserted, never
    // moved out, and unordered_map guarantees that pointers to elements stay valid
    // across rehashing, so the returned char* is stable for the life of Core.
    TMap<FString, FString>& GetInternedTypeNames()
    {
        static TMap<FString, FString> Names;
        return Names;
    }

    std::mutex GTypeNameMutex;
}

const char* InternQualifiedTypeName(const char* RawSignature)
{
    if (!RawSignature || !*RawSignature)
    {
        return "";
    }

    const std::string Qualified = ExtractQualifiedTypeName(RawSignature);
    const FString Key(Qualified.c_str());

    // Called once per type per translation unit, so a lock costs nothing measurable and
    // makes the table safe to fill from any thread that logs or registers first.
    std::lock_guard<std::mutex> Lock(GTypeNameMutex);

    TMap<FString, FString>& Names = GetInternedTypeNames();
    if (FString* Existing = Names.Find(Key))
    {
        return Existing->CStr();
    }

    Names.Add(Key, Key);
    return Names.Find(Key)->CStr();
}
