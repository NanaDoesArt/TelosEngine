#include <clang/AST/ASTContext.h>
#include <clang/Basic/Version.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/CompilerInvocation.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/AST/ASTConsumer.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/MacroArgs.h>
#include <clang/Lex/Lexer.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/FileSystem.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <cstdio>
#endif

namespace
{
constexpr const char* ClassAnnotation = "Telos.Reflection.Class";

std::string ReadFile(const std::filesystem::path& Path)
{
    std::ifstream Input(Path, std::ios::binary);
    if (!Input)
        throw std::runtime_error("Could not open header: " + Path.string());

    std::ostringstream Buffer;
    Buffer << Input.rdbuf();
    return Buffer.str();
}

// Comments are whitespace to the preprocessor, so they may legally appear
// between a reflection macro and the declaration it annotates:
//
//     RCLASS() /* keep the declaration aligned with the comment above */
//     class FThing : public RObject { GENERATED() };
//
// The declaration scanner must skip them exactly like spaces and newlines.
bool IsTriviaOnly(const llvm::StringRef& Buffer, unsigned Begin, unsigned End)
{
    if (Begin > End || End > Buffer.size())
        return false;

    while (Begin < End)
    {
        const char Character = Buffer[Begin];
        if (std::isspace(static_cast<unsigned char>(Character)))
        {
            ++Begin;
            continue;
        }

        if (Character != '/' || Begin + 1 >= End)
            return false;

        if (Buffer[Begin + 1] == '/')
        {
            const size_t Newline = Buffer.find('\n', Begin + 2);
            if (Newline == llvm::StringRef::npos || Newline >= End)
                return true;
            Begin = static_cast<unsigned>(Newline + 1);
            continue;
        }

        if (Buffer[Begin + 1] == '*')
        {
            const size_t CommentEnd = Buffer.find("*/", Begin + 2);
            if (CommentEnd == llvm::StringRef::npos || CommentEnd + 2 > End)
                return false;
            Begin = static_cast<unsigned>(CommentEnd + 2);
            continue;
        }

        return false;
    }

    return true;
}

// Translation phase 2 removes every backslash-newline pair before the
// preprocessor forms tokens. Every source scan below operates on this logical
// form so a macro invocation split across physical lines is still complete.
std::string NormalizeLineSplices(const std::string& PhysicalContent)
{
    std::string Content;
    Content.reserve(PhysicalContent.size());
    for (size_t Index = 0; Index < PhysicalContent.size(); ++Index)
    {
        if (PhysicalContent[Index] == '\\' && Index + 1 < PhysicalContent.size() &&
            PhysicalContent[Index + 1] == '\n')
        {
            ++Index;
            continue;
        }
        if (PhysicalContent[Index] == '\\' && Index + 2 < PhysicalContent.size() &&
            PhysicalContent[Index + 1] == '\r' &&
            PhysicalContent[Index + 2] == '\n')
        {
            Index += 2;
            continue;
        }
        Content.push_back(PhysicalContent[Index]);
    }
    return Content;
}

// Replaces comments with spaces while preserving line breaks. The reflection
// alias scanner only needs directive text, and losing comments prevents an
// example such as "// #define MY_CLASS RCLASS" from becoming a false alias.
std::string StripComments(const std::string& Input)
{
    enum class EState { Code, LineComment, BlockComment, String, Character };
    EState State = EState::Code;

    std::string Result;
    Result.reserve(Input.size());
    for (size_t Index = 0; Index < Input.size(); ++Index)
    {
        const char Character = Input[Index];
        switch (State)
        {
        case EState::BlockComment:
            if (Character == '*' && Index + 1 < Input.size() &&
                Input[Index + 1] == '/')
            {
                Result += "  ";
                ++Index;
                State = EState::Code;
            }
            else
            {
                Result.push_back(Character == '\n' ? '\n' : ' ');
            }
            break;

        case EState::LineComment:
            if (Character == '\n')
            {
                Result.push_back('\n');
                State = EState::Code;
            }
            else
            {
                Result.push_back(' ');
            }
            break;

        case EState::String:
        case EState::Character:
            Result.push_back(Character);
            if (Character == '\\' && Index + 1 < Input.size())
                Result.push_back(Input[++Index]);
            else if ((State == EState::String && Character == '"') ||
                     (State == EState::Character && Character == '\''))
                State = EState::Code;
            break;

        case EState::Code:
            if (Character == '/' && Index + 1 < Input.size() &&
                Input[Index + 1] == '/')
            {
                Result += "  ";
                ++Index;
                State = EState::LineComment;
            }
            else if (Character == '/' && Index + 1 < Input.size() &&
                     Input[Index + 1] == '*')
            {
                Result += "  ";
                ++Index;
                State = EState::BlockComment;
            }
            else
            {
                Result.push_back(Character);
                if (Character == '"')
                    State = EState::String;
                else if (Character == '\'')
                    State = EState::Character;
            }
            break;
        }
    }
    return Result;
}

struct FReflectionMacroDefinition
{
    std::string Name;
    std::string Replacement;
    // A function-like alias is only a candidate when followed by '(';
    // object-like aliases (such as the class annotation attribute) may be
    // used directly before a declaration.
    bool bFunctionLike = false;
};

struct FHeaderInclude
{
    std::string Name;
    bool bAngled = false;
};

struct FScannedHeader
{
    std::vector<FReflectionMacroDefinition> Definitions;
    std::vector<FHeaderInclude> Includes;
};

bool IsIdentifierStart(char Character)
{
    return std::isalpha(static_cast<unsigned char>(Character)) || Character == '_';
}

bool IsIdentifierContinue(char Character)
{
    return IsIdentifierStart(Character) ||
           std::isdigit(static_cast<unsigned char>(Character));
}

FScannedHeader ScanDirectives(const std::string& PhysicalContent)
{
    FScannedHeader Result;
    const std::string Content = StripComments(NormalizeLineSplices(PhysicalContent));

    size_t Offset = 0;
    while (Offset < Content.size())
    {
        const size_t LineEnd = Content.find('\n', Offset);
        llvm::StringRef Line(Content.data() + Offset,
                             (LineEnd == std::string::npos ? Content.size() : LineEnd) - Offset);
        Offset = LineEnd == std::string::npos ? Content.size() : LineEnd + 1;

        Line = Line.ltrim();
        if (!Line.consume_front("#"))
            continue;

        Line = Line.ltrim();
        const size_t KeywordEnd = Line.find_first_of(" \t");
        const llvm::StringRef Keyword = Line.take_front(KeywordEnd);
        Line = KeywordEnd == llvm::StringRef::npos ? llvm::StringRef() : Line.drop_front(KeywordEnd).ltrim();

        if (Keyword == "define")
        {
            size_t NameEnd = 0;
            while (NameEnd < Line.size() && IsIdentifierContinue(Line[NameEnd]))
                ++NameEnd;
            if (NameEnd == 0 || !IsIdentifierStart(Line[0]))
                continue;

            Result.Definitions.push_back({
                Line.take_front(NameEnd).str(),
                Line.drop_front(NameEnd).trim().str(),
                NameEnd < Line.size() && Line[NameEnd] == '('});
        }
        else if (Keyword == "include")
        {
            if (Line.size() < 2)
                continue;

            if (Line.front() == '"' || Line.front() == '<')
            {
                const char Close = Line.front() == '"' ? '"' : '>';
                const size_t ClosePosition = Line.find(Close, 1);
                if (ClosePosition != llvm::StringRef::npos)
                {
                    Result.Includes.push_back({
                        Line.slice(1, ClosePosition).str(),
                        Line.front() == '<'});
                }
            }
        }
    }

    return Result;
}

std::string FindAliasKind(
    const std::string& Replacement,
    const std::unordered_map<std::string, std::string>& Kinds)
{
    size_t Offset = 0;
    while (Offset < Replacement.size())
    {
        if (Replacement[Offset] == '"' || Replacement[Offset] == '\'')
        {
            const char Quote = Replacement[Offset++];
            while (Offset < Replacement.size())
            {
                if (Replacement[Offset] == '\\')
                {
                    Offset += std::min<size_t>(2, Replacement.size() - Offset);
                    continue;
                }
                if (Replacement[Offset++] == Quote)
                    break;
            }
            continue;
        }

        if (!IsIdentifierStart(Replacement[Offset]))
        {
            ++Offset;
            continue;
        }

        const size_t Start = Offset++;
        while (Offset < Replacement.size() && IsIdentifierContinue(Replacement[Offset]))
            ++Offset;

        const auto Found = Kinds.find(Replacement.substr(Start, Offset - Start));
        if (Found != Kinds.end())
            return Found->second;
    }
    return {};
}

bool ReplacementMentionsAny(
    const std::string& Replacement,
    const std::unordered_set<std::string>& Names)
{
    size_t Offset = 0;
    while (Offset < Replacement.size())
    {
        if (Replacement[Offset] == '"' || Replacement[Offset] == '\'')
        {
            const char Quote = Replacement[Offset++];
            while (Offset < Replacement.size())
            {
                if (Replacement[Offset] == '\\')
                {
                    Offset += std::min<size_t>(2, Replacement.size() - Offset);
                    continue;
                }
                if (Replacement[Offset++] == Quote)
                    break;
            }
            continue;
        }

        if (!IsIdentifierStart(Replacement[Offset]))
        {
            ++Offset;
            continue;
        }

        const size_t Start = Offset++;
        while (Offset < Replacement.size() && IsIdentifierContinue(Replacement[Offset]))
            ++Offset;

        if (Names.count(Replacement.substr(Start, Offset - Start)) != 0)
            return true;
    }
    return false;
}

std::unordered_map<std::string, bool> ResolveReflectionAliases(
    const std::vector<FReflectionMacroDefinition>& Definitions,
    std::unordered_map<std::string, std::string>& Kinds)
{
    // Maps every macro name that can produce a reflection declaration to
    // whether it must be followed by '(' at its use site.
    std::unordered_map<std::string, bool> Aliases = {
        {"RCLASS", true},
        {"RSTRUCT", true},
        {"RINTERFACE", true},
        {"RENUM", true},
        {"RCLASS_LEGACY", true},
        {"RINTERFACE_LEGACY", true},
        {"TELOS_REFLECTION_CLASS_ANNOTATION", false}};

    // Only the three declaration macros associate a following record directly.
    // Legacy and annotation macros are discovered through their vars/attrs, so
    // aliasing them must not manufacture a type-macro expansion at the use site.
    Kinds = {
        {"RCLASS", "RCLASS"},
        {"RSTRUCT", "RSTRUCT"},
        {"RINTERFACE", "RINTERFACE"},
        {"RENUM", "RENUM"}};

    std::unordered_set<std::string> AliasNames;
    for (const auto& Alias : Aliases)
        AliasNames.insert(Alias.first);

    bool Changed = true;
    while (Changed)
    {
        Changed = false;
        for (const FReflectionMacroDefinition& Definition : Definitions)
        {
            if (AliasNames.count(Definition.Name) != 0)
                continue;

            const std::string Kind = FindAliasKind(Definition.Replacement, Kinds);
            if (Kind.empty() &&
                !ReplacementMentionsAny(Definition.Replacement, AliasNames))
                continue;

            AliasNames.insert(Definition.Name);
            Aliases.emplace(Definition.Name, Definition.bFunctionLike);
            if (!Kind.empty())
                Kinds.emplace(Definition.Name, Kind);
            Changed = true;
        }
    }
    return Aliases;
}

std::vector<std::filesystem::path> GetIncludeDirectories(
    const std::vector<std::string>& CompilerArguments)
{
    std::vector<std::filesystem::path> Directories;
    for (size_t Index = 0; Index < CompilerArguments.size(); ++Index)
    {
        const std::string& Argument = CompilerArguments[Index];
        if (Argument == "-I" && Index + 1 < CompilerArguments.size())
        {
            Directories.emplace_back(CompilerArguments[++Index]);
        }
        else if (Argument.size() > 2 && Argument.rfind("-I", 0) == 0)
        {
            Directories.emplace_back(Argument.substr(2));
        }
    }
    return Directories;
}

std::optional<std::filesystem::path> ResolveIncludedHeader(
    const std::filesystem::path& IncludingHeader,
    const FHeaderInclude& Include,
    const std::vector<std::filesystem::path>& IncludeDirectories)
{
    const auto TryPath = [](const std::filesystem::path& Candidate)
        -> std::optional<std::filesystem::path>
    {
        std::error_code Error;
        if (!std::filesystem::is_regular_file(Candidate, Error))
            return std::nullopt;

        const std::filesystem::path Canonical =
            std::filesystem::weakly_canonical(Candidate, Error);
        if (Error)
            return std::nullopt;
        return Canonical;
    };

    if (!Include.bAngled)
    {
        if (auto Found = TryPath(IncludingHeader.parent_path() / Include.Name))
            return Found;
    }

    for (const std::filesystem::path& Directory : IncludeDirectories)
    {
        if (auto Found = TryPath(Directory / Include.Name))
            return Found;
    }
    return std::nullopt;
}

void CollectReflectionMacroDefinitions(
    const std::filesystem::path& Header,
    const std::vector<std::filesystem::path>& IncludeDirectories,
    std::unordered_map<std::string, FScannedHeader>& ScannedHeaders,
    std::unordered_set<std::string>& VisitedHeaders,
    std::vector<FReflectionMacroDefinition>& Definitions)
{
    std::error_code Error;
    const std::filesystem::path Canonical =
        std::filesystem::weakly_canonical(Header, Error);
    if (Error || !VisitedHeaders.insert(Canonical.generic_string()).second)
        return;

    auto Scanned = ScannedHeaders.find(Canonical.generic_string());
    if (Scanned == ScannedHeaders.end())
    {
        std::ifstream Input(Canonical, std::ios::binary);
        if (!Input)
            return;
        std::ostringstream Buffer;
        Buffer << Input.rdbuf();
        Scanned = ScannedHeaders.emplace(
            Canonical.generic_string(), ScanDirectives(Buffer.str())).first;
    }

    Definitions.insert(Definitions.end(),
                       Scanned->second.Definitions.begin(),
                       Scanned->second.Definitions.end());

    for (const FHeaderInclude& Include : Scanned->second.Includes)
    {
        const auto Included = ResolveIncludedHeader(Canonical, Include, IncludeDirectories);
        if (Included)
            CollectReflectionMacroDefinitions(
                *Included, IncludeDirectories, ScannedHeaders, VisitedHeaders, Definitions);
    }
}

struct FGeneratedBodyExpansion { clang::SourceLocation Location; };
struct FGeneratedBodyDefinition { unsigned Line = 0; std::string Declaration; };
struct FMetadataDefinition { std::string Name, Value; };

std::vector<FMetadataDefinition> ParseMetadataText(
    const std::string& Text,
    const std::string& Declaration)
{
    std::vector<FMetadataDefinition> Result;
    auto Trim = [](const std::string& Value)
    {
        const size_t First = Value.find_first_not_of(" \t\r\n");
        if (First == std::string::npos) return std::string();
        const size_t Last = Value.find_last_not_of(" \t\r\n");
        return Value.substr(First, Last - First + 1);
    };

    std::vector<std::string> Items;
    size_t Start = 0;
    char Quote = 0;
    bool Escaped = false;
    for (size_t Index = 0; Index <= Text.size(); ++Index)
    {
        const char Character = Index < Text.size() ? Text[Index] : ',';
        if (Quote)
        {
            if (Escaped)
                Escaped = false;
            else if (Character == '\\')
                Escaped = true;
            else if (Character == Quote)
                Quote = 0;
        }
        else if (Character == '"' || Character == '\'')
        {
            Quote = Character;
        }
        else if (Character == ',')
        {
            Items.push_back(Text.substr(Start, Index - Start));
            Start = Index + 1;
        }
    }
    if (Quote)
        throw std::runtime_error("Unterminated quoted metadata value on '" + Declaration + "'.");

    std::unordered_set<std::string> Keys;
    for (const std::string& RawItem : Items)
    {
        const std::string Item = Trim(RawItem);
        if (Item.empty())
            continue;

        const size_t Equals = Item.find('=');
        std::string Key = Trim(Item.substr(0, Equals));
        std::string Value = Equals == std::string::npos
            ? std::string() : Trim(Item.substr(Equals + 1));
        if (Key.empty() || !IsIdentifierStart(Key.front()) ||
            !std::all_of(Key.begin() + 1, Key.end(), IsIdentifierContinue))
            throw std::runtime_error("Invalid metadata key '" + Key + "' on '" + Declaration + "'.");
        if (Equals != std::string::npos && Value.empty())
            throw std::runtime_error("Metadata key '" + Key + "' on '" + Declaration + "' has no value.");
        if (Value.size() >= 2 &&
            ((Value.front() == '"' && Value.back() == '"') ||
             (Value.front() == '\'' && Value.back() == '\'')))
            Value = Value.substr(1, Value.size() - 2);
        if (!Keys.insert(Key).second)
            throw std::runtime_error("Metadata key '" + Key + "' is repeated on '" + Declaration + "'.");
        Result.push_back({std::move(Key), std::move(Value)});
    }
    return Result;
}

std::vector<FMetadataDefinition> ParseMetadata(
    const clang::AnnotateAttr* Annotation,
    const std::string& Declaration)
{
    if (!Annotation || Annotation->args().empty())
        return {};

    const auto* Literal = llvm::dyn_cast<clang::StringLiteral>(
        (*Annotation->args().begin())->IgnoreParenImpCasts());
    if (!Literal)
        throw std::runtime_error("Metadata on '" + Declaration + "' must use literal arguments.");

    return ParseMetadataText(Literal->getString().str(), Declaration);
}

struct FReflectedMemberDefinition
{
    enum class EKind { Property, Function };
    EKind Kind = EKind::Property;
    std::string Owner, Name, DisplayName, Signature;
    std::vector<FMetadataDefinition> Metadata;
    bool IsClass = false, IsOverloaded = false, UsesGeneratedAccess = false;
};

struct FTypeMacroExpansion
{
    std::string Name;
    std::string Metadata;
    clang::SourceLocation Begin;
    clang::SourceLocation End;
};

struct FDiscoveredTypes
{
    std::vector<std::string> Classes;
    std::unordered_map<std::string, std::string> ClassSuperNames;
    std::vector<std::string> Structs;
    std::unordered_map<std::string, std::vector<std::string>> EnumValues;
    std::vector<std::string> Interfaces;
    std::vector<FGeneratedBodyDefinition> BodyDefinitions;
    std::vector<FReflectedMemberDefinition> Members;
    std::unordered_map<std::string, std::vector<FMetadataDefinition>> TypeMetadata;
};

struct FClassVisitor final : clang::RecursiveASTVisitor<FClassVisitor>
{
    FClassVisitor(clang::ASTContext& Context,
                  const std::vector<std::filesystem::path>& Headers,
                  const std::vector<FTypeMacroExpansion>& MacroExpansions,
                  const std::vector<FGeneratedBodyExpansion>& GeneratedExpansions)
        : Context(Context), Sources(Context.getSourceManager())
        , TypeMacros(MacroExpansions)
        , GeneratedBodies(GeneratedExpansions)
    {
        Results.resize(Headers.size());
        for (size_t Index = 0; Index < Headers.size(); ++Index)
            TargetHeaderIndices.emplace(
                std::filesystem::weakly_canonical(Headers[Index]).generic_string(), Index);
    }

    bool VisitCXXRecordDecl(const clang::CXXRecordDecl* Record)
    {
        if (!Record->isThisDeclarationADefinition())
            return true;

        const clang::SourceLocation RecordLocation =
            Sources.getExpansionLoc(Record->getBeginLoc());
        const size_t HeaderIndex = FindHeaderIndex(RecordLocation);
        if (HeaderIndex == Results.size())
            return true;
        FDiscoveredTypes& HeaderTypes = Results[HeaderIndex];

        const unsigned RecordOffset = Sources.getFileOffset(RecordLocation);
        bool Invalid = false;
        const llvm::StringRef Buffer =
            Sources.getBufferData(Sources.getFileID(RecordLocation), &Invalid);
        if (Invalid)
            return true;

        for (const FTypeMacroExpansion& Expansion : TypeMacros)
        {
            const clang::SourceLocation Begin = Sources.getExpansionLoc(Expansion.Begin);
            const clang::SourceLocation End = clang::Lexer::getLocForEndOfToken(
                Sources.getExpansionLoc(Expansion.End), 0, Sources, clang::LangOptions());
            if (Begin.isInvalid() || End.isInvalid() ||
                !Sources.isWrittenInSameFile(Begin, RecordLocation))
                continue;

            const unsigned BeginOffset = Sources.getFileOffset(Begin);
            const unsigned EndOffset = Sources.getFileOffset(End);
            if (BeginOffset >= RecordOffset || EndOffset > RecordOffset)
                continue;

            if (!IsTriviaOnly(Buffer, EndOffset, RecordOffset))
                continue;

            const std::string Name = Record->getQualifiedNameAsString();
            if (!Name.empty())
            {
                if (Expansion.Name == "RCLASS")
                {
                    HeaderTypes.Classes.push_back(Name);
                    if (!Expansion.Metadata.empty())
                    {
                        const auto Metadata = ParseMetadataText(Expansion.Metadata, Name);
                        if (!Metadata.empty())
                            HeaderTypes.TypeMetadata[Name] = Metadata;
                    }
                }
                else if (Expansion.Name == "RSTRUCT")
                {
                    HeaderTypes.Structs.push_back(Name);
                    if (!Expansion.Metadata.empty())
                    {
                        const auto Metadata = ParseMetadataText(Expansion.Metadata, Name);
                        if (!Metadata.empty())
                            HeaderTypes.TypeMetadata[Name] = Metadata;
                    }
                }
                else if (Expansion.Name == "RINTERFACE")
                    HeaderTypes.Interfaces.push_back(Name);
            }
            break;
        }

        // Keep support for existing annotation and legacy marker paths.
        for (const clang::TagDecl* Redeclaration : Record->redecls())
        {
            const auto* CXXRedeclaration =
                llvm::dyn_cast<clang::CXXRecordDecl>(Redeclaration);
            if (!CXXRedeclaration)
                continue;

            for (const clang::AnnotateAttr* Annotation :
                 CXXRedeclaration->specific_attrs<clang::AnnotateAttr>())
            {
                if (Annotation->getAnnotation() != ClassAnnotation)
                    continue;
                const clang::SourceLocation Location =
                    Sources.getExpansionLoc(Annotation->getLocation());
                if (FindHeaderIndex(Location) != HeaderIndex)
                    continue;
                const std::string Name = Record->getQualifiedNameAsString();
                if (!Name.empty())
                    HeaderTypes.Classes.push_back(Name);
                break;
            }
        }

        const std::string RecordName = Record->getQualifiedNameAsString();
        for (const clang::TagDecl* Redeclaration : Record->redecls())
        {
            const auto* CXXRedeclaration = llvm::dyn_cast<clang::CXXRecordDecl>(Redeclaration);
            if (!CXXRedeclaration) continue;
            for (const clang::AnnotateAttr* Annotation :
                 CXXRedeclaration->specific_attrs<clang::AnnotateAttr>())
            {
                const llvm::StringRef Tag = Annotation->getAnnotation();
                if (Tag != ClassAnnotation && Tag != "Telos.Reflection.Struct")
                    continue;
                const auto Metadata = ParseMetadata(Annotation, RecordName);
                if (!Metadata.empty())
                    HeaderTypes.TypeMetadata[RecordName] = Metadata;
            }
        }
        const bool IsClass = std::find(HeaderTypes.Classes.begin(), HeaderTypes.Classes.end(), RecordName) != HeaderTypes.Classes.end();
        const bool IsInterface = std::find(HeaderTypes.Interfaces.begin(), HeaderTypes.Interfaces.end(), RecordName) != HeaderTypes.Interfaces.end();
        const bool IsStruct = std::find(HeaderTypes.Structs.begin(), HeaderTypes.Structs.end(), RecordName) != HeaderTypes.Structs.end();
        if (IsClass || IsInterface || IsStruct)
        {
            ValidateReflectedDeclaration(Record);

            const clang::SourceRange Braces = Record->getBraceRange();
            const clang::SourceLocation Open = Sources.getExpansionLoc(Braces.getBegin());
            const clang::SourceLocation Close = Sources.getExpansionLoc(Braces.getEnd());
            if (Open.isValid() && Close.isValid())
            {
                const unsigned OpenOffset = Sources.getFileOffset(Open);
                const unsigned CloseOffset = Sources.getFileOffset(Close);
                unsigned GeneratedBodyCount = 0;
                for (const FGeneratedBodyExpansion& Body : GeneratedBodies)
                {
                    const clang::SourceLocation Location = Sources.getExpansionLoc(Body.Location);
                    if (Location.isInvalid() || !Sources.isWrittenInSameFile(Location, Open))
                        continue;
                    const unsigned Offset = Sources.getFileOffset(Location);
                    if (Offset <= OpenOffset || Offset >= CloseOffset ||
                        IsInsideNestedRecord(Record, Location))
                        continue;

                    if (++GeneratedBodyCount > 1)
                        throw std::runtime_error(
                            "Reflected type '" + Record->getQualifiedNameAsString() +
                            "' contains more than one GENERATED() marker.");

                    if (IsStruct)
                    {
                        HeaderTypes.BodyDefinitions.push_back({
                            Sources.getExpansionLineNumber(Location),
                            "friend struct TGeneratedReflectionAccess<::" + RecordName + ">;"});
                        continue;
                    }

                    std::vector<std::string> InterfaceNames;
                    std::string SuperName = "RObject";
                    bool HasObjectSuper = false;
                    for (const clang::CXXBaseSpecifier& Base : Record->bases())
                    {
                        const clang::CXXRecordDecl* BaseRecord = Base.getType()->getAsCXXRecordDecl();
                        if (!BaseRecord)
                            continue;
                        const std::string BaseName = BaseRecord->getQualifiedNameAsString();
                        const bool BaseIsInterface = IsInterfaceRecord(BaseRecord);
                        if (BaseIsInterface || IsInterface)
                        {
                            InterfaceNames.push_back(BaseName);
                        }
                        else if (BaseName == "RObject" || IsClassRecord(BaseRecord))
                        {
                            if (HasObjectSuper)
                                throw std::runtime_error(
                                    "Reflected class '" + RecordName +
                                    "' has more than one reflected object base class.");
                            SuperName = BaseName;
                            HasObjectSuper = true;
                        }
                        // Ordinary C++ mixins are intentionally not object superclasses.
                        // Their presence must not replace the RObject-derived base in Super.
                    }

                    if (IsClass)
                        HeaderTypes.ClassSuperNames[RecordName] = SuperName;

                    std::ostringstream TypeList;
                    TypeList << "TInterfaceList<";
                    for (size_t Index = 0; Index < InterfaceNames.size(); ++Index)
                    {
                        if (Index) TypeList << ", ";
                        TypeList << "::" << InterfaceNames[Index];
                    }
                    TypeList << ">";

                    std::ostringstream Declaration;
                    if (IsInterface)
                    {
                        Declaration << "public: using InterfaceBases = " << TypeList.str()
                                    << "; static const char* StaticInterfaceName() { return QualifiedTypeName<::"
                                    << RecordName << ">(); }";
                    }
                    else
                    {
                        Declaration << "public: using ThisClass = ::" << RecordName
                                    << "; using Super = ::" << SuperName
                                    << "; using InterfaceTypes = " << TypeList.str()
                                    << "; static const char* StaticClassName() { return QualifiedTypeName<ThisClass>(); }"
                                    << " const char* GetClassName() const override { return QualifiedTypeName<ThisClass>(); }"
                                    << " void* GetReflectionAddress() override { return static_cast<void*>(this); }"
                                    << " friend class FObjectRegistry;"
                                    << " friend struct TGeneratedReflectionAccess<ThisClass>;"
                                    << " private:";
                    }
                    HeaderTypes.BodyDefinitions.push_back({Sources.getExpansionLineNumber(Location), Declaration.str()});
                }
                if ((IsClass || IsInterface) && GeneratedBodyCount != 1)
                    throw std::runtime_error(
                        "Reflected type '" + Record->getQualifiedNameAsString() +
                        "' requires exactly one GENERATED() marker inside its body.");
            }
        }
        return true;
    }


    // Nested enums declared by reflected classes/structs are first-class reflected
    // types too. The owning record is checked against the active module's discovered
    // declarations, so dependency headers never leak enum registrations into this module.
    bool VisitEnumDecl(const clang::EnumDecl* Enum)
    {
        if (!Enum->isThisDeclarationADefinition() || Enum->getName().empty())
            return true;

        const clang::SourceLocation Location = Sources.getExpansionLoc(Enum->getBeginLoc());
        const size_t HeaderIndex = FindHeaderIndex(Location);
        if (HeaderIndex == Results.size())
            return true;

        FDiscoveredTypes& HeaderTypes = Results[HeaderIndex];
        const auto* Owner = llvm::dyn_cast<clang::CXXRecordDecl>(Enum->getDeclContext());
        bool bReflected = Owner && IsReflectedOwner(Owner, HeaderTypes);

        // Namespace-scope enums opt in with RENUM(), using the same active-macro and
        // declaration-adjacency rules as RCLASS/RSTRUCT. Nested enums need no second marker.
        if (!bReflected)
        {
            const unsigned EnumOffset = Sources.getFileOffset(Location);
            bool Invalid = false;
            const llvm::StringRef Buffer =
                Sources.getBufferData(Sources.getFileID(Location), &Invalid);
            if (!Invalid)
            {
                for (const FTypeMacroExpansion& Expansion : TypeMacros)
                {
                    if (Expansion.Name != "RENUM")
                        continue;
                    const clang::SourceLocation Begin = Sources.getExpansionLoc(Expansion.Begin);
                    const clang::SourceLocation End = clang::Lexer::getLocForEndOfToken(
                        Sources.getExpansionLoc(Expansion.End), 0, Sources, clang::LangOptions());
                    if (Begin.isInvalid() || End.isInvalid() ||
                        !Sources.isWrittenInSameFile(Begin, Location))
                        continue;
                    const unsigned BeginOffset = Sources.getFileOffset(Begin);
                    const unsigned EndOffset = Sources.getFileOffset(End);
                    if (BeginOffset < EnumOffset && EndOffset <= EnumOffset &&
                        IsTriviaOnly(Buffer, EndOffset, EnumOffset))
                    {
                        bReflected = true;
                        if (!Expansion.Metadata.empty())
                        {
                            const std::string EnumName = Enum->getQualifiedNameAsString();
                            const auto Metadata = ParseMetadataText(Expansion.Metadata, EnumName);
                            if (!Metadata.empty())
                                HeaderTypes.TypeMetadata[EnumName] = Metadata;
                        }
                        break;
                    }
                }
            }
        }
        if (!bReflected)
            return true;

        const std::string EnumName = Enum->getQualifiedNameAsString();
        std::vector<std::string>& Values = HeaderTypes.EnumValues[EnumName];
        for (const clang::EnumConstantDecl* Constant : Enum->enumerators())
            Values.push_back(Constant->getQualifiedNameAsString());
        return true;
    }

    bool VisitFieldDecl(const clang::FieldDecl* Field)
    {
        const auto* Annotation = Field->getAttr<clang::AnnotateAttr>();
        const auto* Owner = llvm::dyn_cast<clang::CXXRecordDecl>(Field->getDeclContext());
        if (!Annotation || Annotation->getAnnotation() != "Telos.Reflection.Property" ||
            !Owner || Field->getName().empty())
            return true;

        const size_t HeaderIndex = FindHeaderIndex(Sources.getExpansionLoc(Owner->getLocation()));
        if (HeaderIndex == Results.size() ||
            FindHeaderIndex(Sources.getExpansionLoc(Field->getLocation())) != HeaderIndex)
            return true;
        FDiscoveredTypes& HeaderTypes = Results[HeaderIndex];
        if (!IsReflectedOwner(Owner, HeaderTypes))
            return true;

        const std::string OwnerName = Owner->getQualifiedNameAsString();
        const std::string MemberName = Field->getNameAsString();
        if (Field->isBitField())
            throw std::runtime_error(
                "Reflected member '" + OwnerName + "::" + MemberName +
                "' is a bit-field; reflection cannot take a pointer to a bit-field.");
        if (Field->getType()->isReferenceType())
            throw std::runtime_error(
                "Reflected member '" + OwnerName + "::" + MemberName +
                "' is a reference; reflection cannot form a pointer to a reference member.");
        if (Field->getType().isVolatileQualified())
            throw std::runtime_error(
                "Reflected member '" + OwnerName + "::" + MemberName +
                "' is volatile-qualified, which the reflection descriptor does not support.");

        const bool IsClass = std::find(HeaderTypes.Classes.begin(), HeaderTypes.Classes.end(),
            OwnerName) != HeaderTypes.Classes.end();
        const bool UsesGeneratedAccess = IsClass || HasGeneratedBody(Owner);
        if (!IsClass && IsNonPublicMember(Field->getAccess(), Owner) && !UsesGeneratedAccess)
            throw std::runtime_error(
                "Non-public reflected member '" + Owner->getQualifiedNameAsString() +
                "::" + Field->getNameAsString() +
                "' requires GENERATED() inside its RSTRUCT body.");

        FReflectedMemberDefinition Member;
        Member.Kind = FReflectedMemberDefinition::EKind::Property;
        Member.Metadata = ParseMetadata(Annotation, OwnerName + "::" + MemberName);
        Member.Owner = Owner->getQualifiedNameAsString();
        Member.Name = Member.DisplayName = Field->getNameAsString();
        Member.IsClass = IsClass;
        Member.UsesGeneratedAccess = UsesGeneratedAccess;
        HeaderTypes.Members.push_back(std::move(Member));
        return true;
    }

    bool VisitCXXMethodDecl(const clang::CXXMethodDecl* Method)
    {
        const auto* Annotation = Method->getAttr<clang::AnnotateAttr>();
        const auto* Owner = Method->getParent();
        if (!Annotation || Annotation->getAnnotation() != "Telos.Reflection.Function" ||
            !Owner || Method->isImplicit())
            return true;

        const size_t HeaderIndex = FindHeaderIndex(Sources.getExpansionLoc(Owner->getLocation()));
        if (HeaderIndex == Results.size() ||
            FindHeaderIndex(Sources.getExpansionLoc(Method->getLocation())) != HeaderIndex)
            return true;
        FDiscoveredTypes& HeaderTypes = Results[HeaderIndex];
        if (!IsReflectedOwner(Owner, HeaderTypes))
            return true;
        if (Method->isStatic() || llvm::isa<clang::CXXConstructorDecl>(Method) ||
            llvm::isa<clang::CXXDestructorDecl>(Method) || Method->getDescribedFunctionTemplate())
            throw std::runtime_error("RFUNCTION() requires a non-static, non-template member function.");

        const std::string OwnerName = Owner->getQualifiedNameAsString();
        if (Method->isVariadic())
            throw std::runtime_error(
                "Reflected function '" + OwnerName + "::" + Method->getNameAsString() +
                "' is variadic; reflection requires a fixed parameter list.");
        if (Method->getRefQualifier() != clang::RQ_None)
            throw std::runtime_error(
                "Reflected function '" + OwnerName + "::" + Method->getNameAsString() +
                "' is ref-qualified; reflection requires an unqualified member function.");

        unsigned Overloads = 0;
        for (const clang::NamedDecl* Candidate : Owner->lookup(Method->getDeclName()))
            if (llvm::isa<clang::CXXMethodDecl>(Candidate)) ++Overloads;

        clang::PrintingPolicy Policy(Context.getLangOpts());
        std::ostringstream Signature, Display;
        const std::string Name = Method->getNameAsString();
        Signature << Method->getReturnType().getAsString(Policy) << " ("
                  << Owner->getQualifiedNameAsString() << "::*)(";
        Display << Name << "(";
        for (unsigned Index = 0; Index < Method->getNumParams(); ++Index)
        {
            const std::string Parameter = Method->getParamDecl(Index)->getType().getAsString(Policy);
            if (Index) { Signature << ", "; Display << ", "; }
            Signature << Parameter;
            Display << Parameter;
        }
        Signature << ")";
        Display << ")";
        if (Method->isConst()) { Signature << " const"; Display << " const"; }
        if (Method->getRefQualifier() == clang::RQ_LValue)
        { Signature << " &"; Display << " &"; }
        else if (Method->getRefQualifier() == clang::RQ_RValue)
        { Signature << " &&"; Display << " &&"; }
        if (const auto* Proto = Method->getType()->getAs<clang::FunctionProtoType>();
            Proto && Proto->isNothrow())
        { Signature << " noexcept"; Display << " noexcept"; }

        const bool IsClass = std::find(HeaderTypes.Classes.begin(), HeaderTypes.Classes.end(),
            Owner->getQualifiedNameAsString()) != HeaderTypes.Classes.end();
        const bool UsesGeneratedAccess = IsClass || HasGeneratedBody(Owner);
        if (!IsClass && IsNonPublicMember(Method->getAccess(), Owner) && !UsesGeneratedAccess)
            throw std::runtime_error(
                "Non-public reflected function '" + Owner->getQualifiedNameAsString() +
                "::" + Name + "' requires GENERATED() inside its RSTRUCT body.");

        FReflectedMemberDefinition Member;
        Member.Kind = FReflectedMemberDefinition::EKind::Function;
        Member.Metadata = ParseMetadata(Annotation, OwnerName + "::" + Name);
        Member.Owner = Owner->getQualifiedNameAsString();
        Member.Name = Name;
        Member.DisplayName = Overloads > 1 ? Display.str() : Name;
        Member.Signature = Signature.str();
        Member.IsClass = IsClass;
        Member.IsOverloaded = Overloads > 1;
        Member.UsesGeneratedAccess = UsesGeneratedAccess;
        HeaderTypes.Members.push_back(std::move(Member));
        return true;
    }

    bool VisitVarDecl(const clang::VarDecl* Declaration)
    {
        const clang::AnnotateAttr* Annotation =
            Declaration->getAttr<clang::AnnotateAttr>();
        if (!Annotation || Annotation->getAnnotation() != ClassAnnotation)
            return true;
        const clang::SourceLocation Location =
            Sources.getExpansionLoc(Declaration->getLocation());
        const size_t HeaderIndex = FindHeaderIndex(Location);
        if (HeaderIndex == Results.size())
            return true;
        const auto* Record =
            llvm::dyn_cast<clang::CXXRecordDecl>(Declaration->getDeclContext());
        if (!Record || !Record->isThisDeclarationADefinition())
            return true;
        const std::string Name = Record->getQualifiedNameAsString();
        if (!Name.empty())
            Results[HeaderIndex].Classes.push_back(Name);
        return true;
    }

    // A GENERATED() expansion belongs to the innermost record whose braces contain it.
    // Without this check, an outer reflected class could accidentally consume the marker
    // belonging to a nested reflected class when the outer marker appears later in the body.
    bool IsInsideNestedRecord(
        const clang::CXXRecordDecl* Record,
        clang::SourceLocation Location) const
    {
        const unsigned Offset = Sources.getFileOffset(Location);
        for (const clang::Decl* Declaration : Record->decls())
        {
            const auto* Nested = llvm::dyn_cast<clang::CXXRecordDecl>(Declaration);
            if (!Nested || !Nested->isThisDeclarationADefinition())
                continue;

            const clang::SourceRange Braces = Nested->getBraceRange();
            const clang::SourceLocation Open = Sources.getExpansionLoc(Braces.getBegin());
            const clang::SourceLocation Close = Sources.getExpansionLoc(Braces.getEnd());
            if (Open.isInvalid() || Close.isInvalid() ||
                !Sources.isWrittenInSameFile(Open, Location))
                continue;

            const unsigned OpenOffset = Sources.getFileOffset(Open);
            const unsigned CloseOffset = Sources.getFileOffset(Close);
            if (Offset > OpenOffset && Offset < CloseOffset)
                return true;
        }
        return false;
    }

    bool IsNonPublicMember(
        clang::AccessSpecifier Access,
        const clang::CXXRecordDecl* Owner) const
    {
        if (Access == clang::AS_public)
            return false;
        if (Access == clang::AS_none)
            return Owner->isClass();
        return true;
    }

    bool HasGeneratedBody(const clang::CXXRecordDecl* Record) const
    {
        const clang::SourceRange Braces = Record->getBraceRange();
        const clang::SourceLocation Open = Sources.getExpansionLoc(Braces.getBegin());
        const clang::SourceLocation Close = Sources.getExpansionLoc(Braces.getEnd());
        if (Open.isInvalid() || Close.isInvalid())
            return false;

        const unsigned OpenOffset = Sources.getFileOffset(Open);
        const unsigned CloseOffset = Sources.getFileOffset(Close);
        for (const FGeneratedBodyExpansion& Body : GeneratedBodies)
        {
            const clang::SourceLocation Location = Sources.getExpansionLoc(Body.Location);
            if (Location.isInvalid() || !Sources.isWrittenInSameFile(Location, Open) ||
                IsInsideNestedRecord(Record, Location))
                continue;
            const unsigned Offset = Sources.getFileOffset(Location);
            if (Offset > OpenOffset && Offset < CloseOffset)
                return true;
        }
        return false;
    }

    size_t FindHeaderIndex(clang::SourceLocation Location) const
    {
        if (Location.isInvalid())
            return Results.size();

        Location = Sources.getExpansionLoc(Location);
        if (Location.isInvalid())
            return Results.size();

        const clang::FileID File = Sources.getFileID(Location);
        const unsigned FileKey = File.getHashValue();
        if (const auto Cached = SourceFileIndices.find(FileKey);
            Cached != SourceFileIndices.end())
            return Cached->second;

        const llvm::StringRef Filename = Sources.getFilename(Location);
        if (Filename.empty())
            return Results.size();

        const auto Found = TargetHeaderIndices.find(
            std::filesystem::weakly_canonical(Filename.str()).generic_string());
        const size_t HeaderIndex =
            Found == TargetHeaderIndices.end() ? Results.size() : Found->second;
        SourceFileIndices.emplace(FileKey, HeaderIndex);
        return HeaderIndex;
    }

    bool IsReflectedOwner(
        const clang::CXXRecordDecl* Owner,
        const FDiscoveredTypes& HeaderTypes) const
    {
        const std::string Name = Owner->getQualifiedNameAsString();
        return std::find(HeaderTypes.Classes.begin(), HeaderTypes.Classes.end(), Name) !=
                   HeaderTypes.Classes.end() ||
               std::find(HeaderTypes.Structs.begin(), HeaderTypes.Structs.end(), Name) !=
                   HeaderTypes.Structs.end();
    }

    // Reflection generates a namespace-qualified name and takes template
    // arguments in generated code. Declarations that cannot be named that way
    // must be rejected here, with the offending declaration, instead of
    // producing a registration source that only fails during compilation.
    void ValidateReflectedDeclaration(const clang::CXXRecordDecl* Record) const
    {
        const std::string Name = Record->getQualifiedNameAsString();
        const std::string Display = Name.empty() ? "<anonymous>" : Name;

        if (Record->isLocalClass())
            throw std::runtime_error(
                "Reflected type '" + Display + "' is declared inside a function; "
                "reflection requires namespace or class scope.");

        if (Record->isInAnonymousNamespace())
            throw std::runtime_error(
                "Reflected type '" + Display + "' is declared in an anonymous namespace; "
                "reflection requires a name that generated translation units can refer to.");

        if (Record->getDescribedClassTemplate() || Record->isTemplated() ||
            Record->getTemplateDepth() > 0 ||
            Record->getTemplateSpecializationKind() != clang::TSK_Undeclared)
            throw std::runtime_error(
                "Reflected type '" + Display + "' is a template or template "
                "specialization; reflection requires a concrete, non-template "
                "class or struct.");
    }

    bool IsClassRecord(const clang::CXXRecordDecl* Record) const
    {
        const clang::SourceLocation RecordLocation =
            Sources.getExpansionLoc(Record->getBeginLoc());
        if (RecordLocation.isInvalid())
            return false;
        const unsigned RecordOffset = Sources.getFileOffset(RecordLocation);
        bool Invalid = false;
        const llvm::StringRef Buffer =
            Sources.getBufferData(Sources.getFileID(RecordLocation), &Invalid);
        if (Invalid)
            return false;

        for (const FTypeMacroExpansion& Expansion : TypeMacros)
        {
            if (Expansion.Name != "RCLASS")
                continue;
            const clang::SourceLocation Begin = Sources.getExpansionLoc(Expansion.Begin);
            const clang::SourceLocation End = clang::Lexer::getLocForEndOfToken(
                Sources.getExpansionLoc(Expansion.End), 0, Sources, clang::LangOptions());
            if (Begin.isInvalid() || End.isInvalid() ||
                !Sources.isWrittenInSameFile(Begin, RecordLocation))
                continue;

            const unsigned EndOffset = Sources.getFileOffset(End);
            if (EndOffset > RecordOffset)
                continue;

            if (IsTriviaOnly(Buffer, EndOffset, RecordOffset))
                return true;
        }
        return false;
    }

    bool IsInterfaceRecord(const clang::CXXRecordDecl* Record) const
    {
        const clang::SourceLocation RecordLocation =
            Sources.getExpansionLoc(Record->getBeginLoc());
        if (RecordLocation.isInvalid())
            return false;
        const unsigned RecordOffset = Sources.getFileOffset(RecordLocation);
        bool Invalid = false;
        const llvm::StringRef Buffer =
            Sources.getBufferData(Sources.getFileID(RecordLocation), &Invalid);
        if (Invalid)
            return false;

        for (const FTypeMacroExpansion& Expansion : TypeMacros)
        {
            if (Expansion.Name != "RINTERFACE")
                continue;
            const clang::SourceLocation Begin = Sources.getExpansionLoc(Expansion.Begin);
            const clang::SourceLocation End = clang::Lexer::getLocForEndOfToken(
                Sources.getExpansionLoc(Expansion.End), 0, Sources, clang::LangOptions());
            if (Begin.isInvalid() || End.isInvalid() ||
                !Sources.isWrittenInSameFile(Begin, RecordLocation))
                continue;

            const unsigned EndOffset = Sources.getFileOffset(End);
            if (EndOffset > RecordOffset)
                continue;

            if (IsTriviaOnly(Buffer, EndOffset, RecordOffset))
                return true;
        }
        return false;
    }

    clang::ASTContext& Context;
    clang::SourceManager& Sources;
    const std::vector<FTypeMacroExpansion>& TypeMacros;
    const std::vector<FGeneratedBodyExpansion>& GeneratedBodies;
    std::unordered_map<std::string, size_t> TargetHeaderIndices;
    mutable std::unordered_map<unsigned, size_t> SourceFileIndices;
    std::vector<FDiscoveredTypes> Results;
};

struct FMacroMutationRecord
{
    size_t Ordinal = 0;
    unsigned FileKey = 0;
    std::vector<size_t> ActiveCandidates;
};

struct FMacroUseRecord
{
    size_t Candidate = 0;
    size_t LastOrdinal = 0;
};

struct FReflectionParseState
{
    std::vector<std::filesystem::path> Headers;
    std::unordered_set<std::string> CandidateHeaderPaths;
    std::unordered_map<std::string, size_t> CandidateHeaderIndices;
    std::vector<FTypeMacroExpansion> TypeMacros;
    std::vector<FGeneratedBodyExpansion> GeneratedBodies;
    std::vector<FDiscoveredTypes> Results;

    // Every file the preprocessor opened, for the generated depfile.
    std::unordered_set<std::string> Dependencies;

    // Batched parsing is only valid while each candidate sees the same
    // preprocessor environment it would see alone. Track where macro
    // mutations happen and which candidate include trees observe them.
    std::vector<std::unordered_set<unsigned>> CandidateClosures;
    std::unordered_map<std::string, std::vector<FMacroMutationRecord>> MacroMutations;
    std::unordered_map<std::string, std::vector<FMacroUseRecord>> MacroUses;
    size_t MacroEventOrdinal = 0;

    bool RequiresIsolatedParsing = false;
    bool Parsed = false;

    void DetectMacroLeaks()
    {
        for (const auto& Entry : MacroMutations)
        {
            const auto Uses = MacroUses.find(Entry.first);
            if (Uses == MacroUses.end())
                continue;

            for (const FMacroMutationRecord& Mutation : Entry.second)
            {
                for (const FMacroUseRecord& Use : Uses->second)
                {
                    // A use before the mutation cannot observe it. A use by a
                    // candidate that contains the mutating file would see the
                    // same mutation in its own isolated parse.
                    if (Use.LastOrdinal <= Mutation.Ordinal)
                        continue;
                    if (std::find(Mutation.ActiveCandidates.begin(),
                                  Mutation.ActiveCandidates.end(),
                                  Use.Candidate) != Mutation.ActiveCandidates.end())
                        continue;
                    if (Use.Candidate < CandidateClosures.size() &&
                        CandidateClosures[Use.Candidate].count(Mutation.FileKey) != 0)
                        continue;

                    RequiresIsolatedParsing = true;
                    return;
                }
            }
        }
    }
};

class FReflectionPPCallbacks final : public clang::PPCallbacks
{
public:
    FReflectionPPCallbacks(FReflectionParseState& State, clang::SourceManager& Sources,
                           clang::Preprocessor& Preprocessor)
        : ParseState(State), Sources(Sources), Preprocessor(Preprocessor) {}

    void FileChanged(clang::SourceLocation Location, FileChangeReason Reason,
                     clang::SrcMgr::CharacteristicKind, clang::FileID PrevFile) override
    {
        if (Reason == EnterFile)
        {
            const clang::FileID File = Sources.getFileID(Location);
            const size_t Candidate = File.isInvalid()
                ? ParseState.Headers.size()
                : ResolveCandidateIndex(File);

            if (!File.isInvalid())
            {
                RecordDependency(Location, File);

                const unsigned FileKey = File.getHashValue();
                if (Candidate != ParseState.Headers.size())
                    ParseState.CandidateClosures[Candidate].insert(FileKey);
                for (const size_t Active : ActiveCandidates)
                    ParseState.CandidateClosures[Active].insert(FileKey);
            }

            EnteredCandidates.push_back(Candidate);
            if (Candidate != ParseState.Headers.size())
                ActiveCandidates.push_back(Candidate);
            return;
        }

        if (Reason == ExitFile && !EnteredCandidates.empty())
        {
            const size_t Candidate = EnteredCandidates.back();
            EnteredCandidates.pop_back();
            if (Candidate != ParseState.Headers.size())
                ActiveCandidates.pop_back();
        }
        (void)PrevFile;
    }

    void PragmaDirective(clang::SourceLocation Location,
                         clang::PragmaIntroducerKind) override
    {
        if (ActiveCandidates.empty())
            return;

        const clang::FileID File = Sources.getFileID(Location);
        if (File.isInvalid())
            return;

        bool Invalid = false;
        const llvm::StringRef Buffer = Sources.getBufferData(File, &Invalid);
        if (Invalid)
            return;

        const unsigned Offset = Sources.getFileOffset(Location);
        const size_t LineStart = Buffer.rfind('\n', Offset) == llvm::StringRef::npos
            ? 0
            : Buffer.rfind('\n', Offset) + 1;
        const size_t LineEnd = Buffer.find('\n', Offset);
        llvm::StringRef Directive = Buffer.slice(
            LineStart, LineEnd == llvm::StringRef::npos ? Buffer.size() : LineEnd).trim();

        std::string Compact;
        for (const char Character : Directive)
            if (!std::isspace(static_cast<unsigned char>(Character)))
                Compact.push_back(Character);

        // These directives do not mutate the preprocessing or AST state
        // observed by later headers. In particular, #pragma message is used
        // by the batching regression test and must not disable batching.
        const bool IsNonStatefulPragma =
            Compact == "#pragmaonce" ||
            Compact.rfind("#pragmamessage", 0) == 0 ||
            Compact.rfind("#pragmacomment", 0) == 0 ||
            Compact.rfind("#pragmaregion", 0) == 0 ||
            Compact.rfind("#pragmaendregion", 0) == 0 ||
            Compact.rfind("#pragmamark", 0) == 0;

        // Unknown pragmas are treated conservatively: packing, visibility,
        // compiler attributes, diagnostics, push_macro/pop_macro, and
        // implementation-specific directives can all affect later parsing.
        if (!IsNonStatefulPragma)
            ParseState.RequiresIsolatedParsing = true;
    }

    void InclusionDirective(clang::SourceLocation, const clang::Token&,
                            llvm::StringRef, bool, clang::CharSourceRange,
                            clang::OptionalFileEntryRef File,
                            llvm::StringRef, llvm::StringRef,
                            const clang::Module*, bool,
                            clang::SrcMgr::CharacteristicKind) override
    {
        // InclusionDirective also fires when a header is skipped by an include
        // guard or #pragma once. Recording the resolved file here means a
        // candidate is credited with its full lexical include closure even
        // when the preprocessor does not actually enter the file again. This
        // is what distinguishes "both candidates include the shared header"
        // (safe to batch) from "only one candidate does" (must isolate).
        if (!File)
            return;

        const clang::FileID Target = Sources.translateFile(*File);
        if (Target.isInvalid())
            return;

        const unsigned FileKey = Target.getHashValue();
        for (const size_t Active : ActiveCandidates)
            ParseState.CandidateClosures[Active].insert(FileKey);
    }

    void FileSkipped(const clang::FileEntryRef& SkippedFile,
                     const clang::Token&,
                     clang::SrcMgr::CharacteristicKind) override
    {
        // InclusionDirective may not provide a FileEntryRef for every skipped
        // include (notably pragma-once/header-guard fast paths). Still credit
        // the active candidate with that file in its include closure so a
        // macro defined there is not mistaken for a cross-candidate leak.
        const clang::FileID Target = Sources.translateFile(SkippedFile);
        if (Target.isInvalid())
            return;

        const unsigned FileKey = Target.getHashValue();
        for (const size_t Active : ActiveCandidates)
        {
            if (Active < ParseState.CandidateClosures.size())
                ParseState.CandidateClosures[Active].insert(FileKey);
        }
    }

    void MacroDefined(const clang::Token& MacroName,
                      const clang::MacroDirective*) override
    {
        MarkCandidateHeaderMacroMutation(MacroName.getLocation());
        RecordMacroMutation(MacroName);
    }

    void MacroUndefined(const clang::Token& MacroName,
                        const clang::MacroDefinition&,
                        const clang::MacroDirective*) override
    {
        MarkCandidateHeaderMacroMutation(MacroName.getLocation());
        RecordMacroMutation(MacroName);
    }

    void MacroExpands(const clang::Token& MacroName,
                      const clang::MacroDefinition& Definition,
                      clang::SourceRange Range,
                      const clang::MacroArgs* Arguments) override
    {
        RecordMacroUse(MacroName);

        const clang::IdentifierInfo* Identifier = MacroName.getIdentifierInfo();
        if (!Identifier)
            return;

        const std::string Name = Identifier->getName().str();
        const std::string Kind = ResolveActiveMacroKind(Name, Definition);
        if (!Kind.empty())
        {
            // Classify the active definition at the expansion site. The
            // include-graph scan is only a candidate filter; it must not let an
            // inactive or superseded #define decide the reflected declaration.
            std::string Metadata;
            if ((Kind == "RCLASS" || Kind == "RSTRUCT" || Kind == "RENUM") &&
                Arguments && Arguments->getNumMacroArguments() > 0)
            {
                // RCLASS/RSTRUCT are declaration-prefix markers and intentionally
                // expand to nothing. Preserve their unexpanded variadic tokens here:
                // Clang has no AnnotateAttr to inspect for a prefix-position macro.
                const clang::Token* Argument = Arguments->getUnexpArgument(0);
                for (; Argument && !Argument->is(clang::tok::eof); ++Argument)
                {
                    if (!Metadata.empty())
                        Metadata.push_back(' ');
                    Metadata += clang::Lexer::getSpelling(
                        *Argument, Sources, Preprocessor.getLangOpts());
                }
            }
            ParseState.TypeMacros.push_back({
                Kind, std::move(Metadata), MacroName.getLocation(), Range.getEnd()});
        }
        else if (Name == "GENERATED")
            ParseState.GeneratedBodies.push_back({MacroName.getLocation()});
    }

    void Defined(const clang::Token& MacroName, const clang::MacroDefinition&,
                 clang::SourceRange) override
    {
        RecordMacroUse(MacroName);
    }

    void Ifdef(clang::SourceLocation, const clang::Token& MacroName,
               const clang::MacroDefinition&) override
    {
        RecordMacroUse(MacroName);
    }

    void Ifndef(clang::SourceLocation, const clang::Token& MacroName,
                const clang::MacroDefinition&) override
    {
        RecordMacroUse(MacroName);
    }

    void Elifdef(clang::SourceLocation, const clang::Token& MacroName,
                 const clang::MacroDefinition&) override
    {
        RecordMacroUse(MacroName);
    }

    void Elifndef(clang::SourceLocation, const clang::Token& MacroName,
                  const clang::MacroDefinition&) override
    {
        RecordMacroUse(MacroName);
    }

private:
    static bool IsPrimitiveReflectionMacro(const std::string& Name)
    {
        return Name == "RCLASS" || Name == "RSTRUCT" || Name == "RINTERFACE" || Name == "RENUM";
    }

    std::string ResolveMacroInfoKind(
        const clang::MacroInfo* Info,
        std::unordered_set<std::string>& Visited) const
    {
        if (!Info)
            return {};

        for (const clang::Token& Token : Info->tokens())
        {
            const clang::IdentifierInfo* Identifier = Token.getIdentifierInfo();
            if (!Identifier)
                continue;

            const std::string Name = Identifier->getName().str();
            const clang::MacroDefinition Nested =
                Preprocessor.getMacroDefinition(Identifier);
            const clang::MacroInfo* NestedInfo = Nested.getMacroInfo();
            if (!NestedInfo)
                continue;

            if (IsPrimitiveReflectionMacro(Name) && NestedInfo->tokens().empty())
                return Name;
            if (!Visited.insert(Name).second)
                continue;

            // Resolve through Clang's current macro table, not the lexical
            // include scanner. This also handles aliases defined before their
            // target alias, command-line definitions, #undef, and redefines.
            if (const std::string Kind =
                    ResolveMacroInfoKind(NestedInfo, Visited);
                !Kind.empty())
                return Kind;
        }
        return {};
    }

    std::string ResolveActiveMacroKind(
        const std::string& Name,
        const clang::MacroDefinition& Definition) const
    {
        const clang::MacroInfo* Info = Definition.getMacroInfo();
        if (IsPrimitiveReflectionMacro(Name) && Info && Info->tokens().empty())
            return Name;

        std::unordered_set<std::string> Visited;
        return ResolveMacroInfoKind(Info, Visited);
    }

    size_t ResolveCandidateIndex(clang::FileID File)
    {
        const unsigned FileKey = File.getHashValue();
        if (const auto Cached = FileCandidateIndices.find(FileKey);
            Cached != FileCandidateIndices.end())
            return Cached->second;

        size_t Candidate = ParseState.Headers.size();
        const clang::SourceLocation Start = Sources.getLocForStartOfFile(File);
        const llvm::StringRef Filename = Sources.getFilename(Start);
        if (!Filename.empty())
        {
            std::error_code Error;
            const std::filesystem::path Canonical =
                std::filesystem::weakly_canonical(Filename.str(), Error);
            if (!Error)
            {
                const auto Found = ParseState.CandidateHeaderIndices.find(
                    Canonical.generic_string());
                if (Found != ParseState.CandidateHeaderIndices.end())
                    Candidate = Found->second;
            }
        }

        FileCandidateIndices.emplace(FileKey, Candidate);
        return Candidate;
    }

    void RecordDependency(clang::SourceLocation Location, clang::FileID File)
    {
        const unsigned FileKey = File.getHashValue();
        if (!RecordedDependencyFiles.insert(FileKey).second)
            return;

        const llvm::StringRef Filename = Sources.getFilename(Location);
        if (Filename.empty() || Filename.starts_with("<"))
            return;

        std::error_code Error;
        const std::filesystem::path Canonical =
            std::filesystem::weakly_canonical(Filename.str(), Error);
        if (!Error)
            ParseState.Dependencies.insert(Canonical.generic_string());
    }

    void MarkCandidateHeaderMacroMutation(clang::SourceLocation Location)
    {
        Location = Sources.getSpellingLoc(Location);
        if (Location.isInvalid())
            return;

        const clang::FileID File = Sources.getFileID(Location);
        if (File.isInvalid())
            return;

        if (ResolveCandidateIndex(File) != ParseState.Headers.size())
            ParseState.RequiresIsolatedParsing = true;
    }

    void RecordMacroMutation(const clang::Token& MacroName)
    {
        if (ActiveCandidates.empty())
            return;

        const clang::IdentifierInfo* Identifier = MacroName.getIdentifierInfo();
        const clang::SourceLocation Location = Sources.getSpellingLoc(MacroName.getLocation());
        if (!Identifier || Location.isInvalid())
            return;

        const clang::FileID File = Sources.getFileID(Location);
        if (File.isInvalid())
            return;

        ParseState.MacroMutations[Identifier->getName().str()].push_back({
            ++ParseState.MacroEventOrdinal, File.getHashValue(), ActiveCandidates});
    }

    void RecordMacroUse(const clang::Token& MacroName)
    {
        if (ActiveCandidates.empty())
            return;

        const clang::IdentifierInfo* Identifier = MacroName.getIdentifierInfo();
        if (!Identifier)
            return;

        const size_t Ordinal = ++ParseState.MacroEventOrdinal;
        std::vector<FMacroUseRecord>& Uses =
            ParseState.MacroUses[Identifier->getName().str()];
        for (const size_t Candidate : ActiveCandidates)
        {
            const auto Existing = std::find_if(
                Uses.begin(), Uses.end(),
                [Candidate](const FMacroUseRecord& Use)
                {
                    return Use.Candidate == Candidate;
                });
            if (Existing == Uses.end())
                Uses.push_back({Candidate, Ordinal});
            else
                Existing->LastOrdinal = Ordinal;
        }
    }

    FReflectionParseState& ParseState;
    clang::SourceManager& Sources;
    clang::Preprocessor& Preprocessor;
    std::unordered_map<unsigned, size_t> FileCandidateIndices;
    std::unordered_set<unsigned> RecordedDependencyFiles;
    std::vector<size_t> EnteredCandidates;
    std::vector<size_t> ActiveCandidates;
};

class FReflectionASTConsumer final : public clang::ASTConsumer
{
public:
    explicit FReflectionASTConsumer(FReflectionParseState& State) : ParseState(State) {}

    void HandleTranslationUnit(clang::ASTContext& Context) override
    {
        // One Clang frontend and one AST traversal cover every candidate
        // header. The visitor routes declarations and generated-body markers
        // to per-header result buckets using their expansion source locations.
        FClassVisitor Visitor(Context, ParseState.Headers, ParseState.TypeMacros,
                              ParseState.GeneratedBodies);
        Visitor.TraverseDecl(Context.getTranslationUnitDecl());
        ParseState.Results = std::move(Visitor.Results);
    }

private:
    FReflectionParseState& ParseState;
};

class FReflectionFrontendAction final : public clang::ASTFrontendAction
{
public:
    explicit FReflectionFrontendAction(FReflectionParseState& State) : ParseState(State) {}

protected:
    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(
        clang::CompilerInstance& Compiler, llvm::StringRef) override
    {
        Compiler.getPreprocessor().addPPCallbacks(
            std::make_unique<FReflectionPPCallbacks>(
                ParseState, Compiler.getSourceManager(), Compiler.getPreprocessor()));
        return std::make_unique<FReflectionASTConsumer>(ParseState);
    }

private:
    FReflectionParseState& ParseState;
};

bool HasReflectionDeclarations(
    const std::filesystem::path& Header,
    const std::unordered_map<std::string, bool>& Aliases)
{
    // This is deliberately a lexical check, not a substring search. Reflection
    // macro definitions live in public engine headers, and comments frequently
    // contain example declarations. Neither is a declaration in this header.
    const std::string PhysicalContent = ReadFile(Header);

    // Translation phase 2 removes every backslash-newline pair before the
    // preprocessor forms tokens. Scan that logical source so a valid macro
    // invocation split across physical lines is not accidentally discarded.
    std::string Content;
    Content.reserve(PhysicalContent.size());
    for (size_t Index = 0; Index < PhysicalContent.size(); ++Index)
    {
        if (PhysicalContent[Index] == '\\' && Index + 1 < PhysicalContent.size() &&
            PhysicalContent[Index + 1] == '\n')
        {
            ++Index;
            continue;
        }
        if (PhysicalContent[Index] == '\\' && Index + 2 < PhysicalContent.size() &&
            PhysicalContent[Index + 1] == '\r' &&
            PhysicalContent[Index + 2] == '\n')
        {
            Index += 2;
            continue;
        }
        Content.push_back(PhysicalContent[Index]);
    }

    const auto IsIdentifierStart = [](char Character)
    {
        return std::isalpha(static_cast<unsigned char>(Character)) || Character == '_';
    };
    const auto IsIdentifierContinue = [&](char Character)
    {
        return IsIdentifierStart(Character) ||
               std::isdigit(static_cast<unsigned char>(Character));
    };

    size_t Offset = 0;
    bool AtLineStart = true;
    while (Offset < Content.size())
    {
        const char Character = Content[Offset];

        if (Character == '\n')
        {
            ++Offset;
            AtLineStart = true;
            continue;
        }

        if (AtLineStart && (Character == ' ' || Character == '\t' ||
                            Character == '\r' || Character == '\f'))
        {
            ++Offset;
            continue;
        }

        // Skip preprocessor directives, including backslash-continued macro
        // definitions. Their replacement lists are not source declarations.
        if (AtLineStart && Character == '#')
        {
            while (Offset < Content.size())
            {
                const size_t Newline = Content.find('\n', Offset);
                if (Newline == std::string::npos)
                {
                    Offset = Content.size();
                    break;
                }

                size_t Last = Newline;
                while (Last > Offset && (Content[Last - 1] == '\r' ||
                                         Content[Last - 1] == ' ' ||
                                         Content[Last - 1] == '\t'))
                    --Last;
                Offset = Newline + 1;
                if (Last == 0 || Content[Last - 1] != '\\')
                    break;
            }
            AtLineStart = true;
            continue;
        }

        AtLineStart = false;

        if (Character == '/' && Offset + 1 < Content.size())
        {
            if (Content[Offset + 1] == '/')
            {
                const size_t Newline = Content.find('\n', Offset + 2);
                Offset = Newline == std::string::npos ? Content.size() : Newline;
                continue;
            }
            if (Content[Offset + 1] == '*')
            {
                const size_t End = Content.find("*/", Offset + 2);
                if (End == std::string::npos)
                    return false;
                for (size_t Index = Offset; Index < End + 2; ++Index)
                    if (Content[Index] == '\n')
                        AtLineStart = true;
                Offset = End + 2;
                continue;
            }
        }

        // Ignore ordinary and raw string/character literals. Prefixes are
        // encountered as identifier tokens, so handle raw strings before
        // consuming identifiers.
        size_t RawPrefixLength = 0;
        if (Content.compare(Offset, 4, "u8R\"") == 0) RawPrefixLength = 4;
        else if (Content.compare(Offset, 3, "uR\"") == 0 ||
                 Content.compare(Offset, 3, "UR\"") == 0 ||
                 Content.compare(Offset, 3, "LR\"") == 0 ||
                 Content.compare(Offset, 2, "R\"") == 0) RawPrefixLength =
                     Content.compare(Offset, 2, "R\"") == 0 ? 2 : 3;

        if (RawPrefixLength != 0)
        {
            const size_t DelimiterEnd = Content.find('(', Offset + RawPrefixLength);
            if (DelimiterEnd == std::string::npos ||
                DelimiterEnd - (Offset + RawPrefixLength) > 16)
                return false;
            const std::string Terminator =
                ")" + Content.substr(Offset + RawPrefixLength,
                                     DelimiterEnd - (Offset + RawPrefixLength)) + "\"";
            const size_t End = Content.find(Terminator, DelimiterEnd + 1);
            if (End == std::string::npos)
                return false;
            Offset = End + Terminator.size();
            continue;
        }

        if (Character == '"' || Character == '\'')
        {
            const char Quote = Character;
            ++Offset;
            while (Offset < Content.size())
            {
                if (Content[Offset] == '\\')
                {
                    Offset += std::min<size_t>(2, Content.size() - Offset);
                    continue;
                }
                if (Content[Offset++] == Quote)
                    break;
            }
            continue;
        }

        if (!IsIdentifierStart(Character))
        {
            ++Offset;
            continue;
        }

        const size_t TokenStart = Offset++;
        while (Offset < Content.size() && IsIdentifierContinue(Content[Offset]))
            ++Offset;
        const std::string Token = Content.substr(TokenStart, Offset - TokenStart);
        const auto Alias = Aliases.find(Token);
        if (Alias == Aliases.end())
            continue;

        // A function-like macro invocation must be followed by '('; comments
        // between the name and '(' are whitespace under the preprocessor rules.
        size_t Lookahead = Offset;
        for (;;)
        {
            while (Lookahead < Content.size() &&
                   std::isspace(static_cast<unsigned char>(Content[Lookahead])))
                ++Lookahead;
            if (Lookahead + 1 < Content.size() &&
                Content[Lookahead] == '/' && Content[Lookahead + 1] == '*')
            {
                const size_t End = Content.find("*/", Lookahead + 2);
                if (End == std::string::npos)
                    break;
                Lookahead = End + 2;
                continue;
            }
            if (Lookahead + 1 < Content.size() &&
                Content[Lookahead] == '/' && Content[Lookahead + 1] == '/')
            {
                const size_t End = Content.find('\n', Lookahead + 2);
                if (End == std::string::npos)
                    break;
                Lookahead = End + 1;
                continue;
            }
            break;
        }

        // Function-like macros (including aliases) are only declarations when
        // invoked with an argument list. Object-like aliases, such as the
        // annotation attribute, are used directly before the declaration.
        if (!Alias->second ||
            (Lookahead < Content.size() && Content[Lookahead] == '('))
            return true;
    }

    return false;
}

std::vector<FDiscoveredTypes> DiscoverTypes(
    const std::vector<std::filesystem::path>& Headers,
    const std::vector<std::string>& CompilerArguments,
    std::unordered_set<std::string>& Dependencies)
{
    if (Headers.empty())
        return {};

    auto ParseHeaders = [&](const std::vector<std::filesystem::path>& InputHeaders)
    {
        FReflectionParseState State;
        State.Headers = InputHeaders;
        State.CandidateClosures.resize(InputHeaders.size());
        for (size_t Index = 0; Index < InputHeaders.size(); ++Index)
        {
            const std::string Canonical =
                std::filesystem::weakly_canonical(InputHeaders[Index]).generic_string();
            State.CandidateHeaderPaths.insert(Canonical);
            State.CandidateHeaderIndices.emplace(Canonical, Index);
        }

        // Reuse shared include trees unless a candidate header changes the
        // preprocessor environment. Such modules are retried with isolated
        // translation units to preserve normal per-source-file semantics.
        std::ostringstream Source;
        for (const std::filesystem::path& Header : InputHeaders)
            Source << "#include \"" << std::filesystem::absolute(Header).generic_string()
                   << "\"\n";

        const std::string VirtualFileName =
            std::filesystem::absolute(InputHeaders.front()).generic_string() +
            ".module-reflection.cpp";
        State.Parsed = clang::tooling::runToolOnCodeWithArgs(
            std::make_unique<FReflectionFrontendAction>(State),
            Source.str(), CompilerArguments, VirtualFileName);
        if (State.Parsed)
            State.DetectMacroLeaks();

        Dependencies.insert(State.Dependencies.begin(), State.Dependencies.end());
        return State;
    };

    FReflectionParseState State = ParseHeaders(Headers);
    if (State.RequiresIsolatedParsing && Headers.size() > 1)
    {
        std::vector<FDiscoveredTypes> IsolatedResults;
        IsolatedResults.reserve(Headers.size());
        for (const std::filesystem::path& Header : Headers)
        {
            FReflectionParseState IsolatedState = ParseHeaders({Header});
            if (!IsolatedState.Parsed || IsolatedState.Results.size() != 1)
                throw std::runtime_error(
                    "Clang could not parse reflected header in isolation: " + Header.string());
            IsolatedResults.push_back(std::move(IsolatedState.Results.front()));
        }
        State.Results = std::move(IsolatedResults);
        State.Parsed = true;
    }

    if (!State.Parsed)
        throw std::runtime_error(
            "Clang could not parse reflected headers for the module.");

    if (State.Results.size() != Headers.size())
        throw std::runtime_error(
            "Clang reflection discovery did not produce results for every candidate header.");

    auto SortUnique = [](std::vector<std::string>& Names)
    {
        std::sort(Names.begin(), Names.end());
        Names.erase(std::unique(Names.begin(), Names.end()), Names.end());
    };
    for (FDiscoveredTypes& Result : State.Results)
    {
        SortUnique(Result.Classes);
        SortUnique(Result.Structs);
        SortUnique(Result.Interfaces);
    }
    return std::move(State.Results);
}

std::string EscapeCppString(const std::string& Value)
{
    std::string Result;
    Result.reserve(Value.size());

    for (const char Character : Value)
    {
        if (Character == '\\' || Character == '"')
            Result.push_back('\\');

        if (Character == '\n')
            Result += "\\n";
        else if (Character == '\r')
            Result += "\\r";
        else if (Character == '\t')
            Result += "\\t";
        else
            Result.push_back(Character);
    }

    return Result;
}

void WriteFile(const std::filesystem::path& Path, const std::string& Content)
{
    if (!Path.parent_path().empty())
        std::filesystem::create_directories(Path.parent_path());
    std::ofstream File(Path, std::ios::binary | std::ios::trunc);
    if (!File)
        throw std::runtime_error("Could not write generated file: " + Path.string());
    File.write(Content.data(), static_cast<std::streamsize>(Content.size()));
    if (!File)
        throw std::runtime_error("Failed while writing generated file: " + Path.string());
}

void WriteFileIfChanged(const std::filesystem::path& Path, const std::string& Content)
{
    if (std::filesystem::exists(Path) && ReadFile(Path) == Content)
        return;
    WriteFile(Path, Content);
}

void ReplaceFile(const std::filesystem::path& Staged, const std::filesystem::path& Destination)
{
#ifdef _WIN32
    if (!MoveFileExW(Staged.c_str(), Destination.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error(
            "Could not replace generated file '" + Destination.string() +
            "' (Windows error " + std::to_string(GetLastError()) + ").");
#else
    if (std::rename(Staged.c_str(), Destination.c_str()) != 0)
        throw std::runtime_error(
            "Could not replace generated file '" + Destination.string() + "'.");
#endif
}

void RemoveStaleGeneratedSidecars(
    const std::filesystem::path& GeneratedDirectory,
    const std::unordered_set<std::string>& CurrentSidecars)
{
    // GeneratedDirectory is private to this module's HeaderTool outputs.
    // Scan it rather than relying only on a manifest: this also cleans stale
    // sidecars produced by older HeaderTool versions before manifests existed.
    for (const std::filesystem::directory_entry& Entry :
         std::filesystem::directory_iterator(GeneratedDirectory))
    {
        if (!Entry.is_regular_file())
            continue;

        const std::string Name = Entry.path().filename().generic_string();
        if (!Name.ends_with(".generated.h") || CurrentSidecars.contains(Name))
            continue;

        std::error_code Error;
        std::filesystem::remove(Entry.path(), Error);
        if (Error)
            throw std::runtime_error(
                "Could not remove stale generated sidecar '" + Name +
                "': " + Error.message());
    }
}

std::filesystem::path GetGeneratedHeaderPath(
    const std::filesystem::path& Header,
    const std::filesystem::path& GeneratedDirectory)
{
    std::filesystem::path Name = Header.filename();
    Name.replace_extension(".generated.h");
    return GeneratedDirectory / Name;
}

std::string EscapeDependencyPath(const std::string& Path)
{
    std::string Result;
    Result.reserve(Path.size());
    for (const char Character : Path)
    {
        if (Character == '\\')
            Result += "\\\\";
        else if (Character == ' ')
            Result += "\\ ";
        else if (Character == '#')
            Result += "\\#";
        else if (Character == '$')
            Result += "$$";
        else
            Result.push_back(Character);
    }
    return Result;
}

void WriteDependencyFile(
    const std::filesystem::path& DependencyFile,
    const std::string& DependencyTarget,
    const std::unordered_set<std::string>& Dependencies,
    const std::filesystem::path& StagingDirectory)
{
    if (DependencyFile.empty())
        return;

    std::error_code StagingError;
    std::filesystem::path StagingRoot =
        std::filesystem::weakly_canonical(StagingDirectory, StagingError);
    if (StagingError)
        StagingRoot = std::filesystem::absolute(StagingDirectory).lexically_normal();
    const std::string StagingPrefix = StagingRoot.generic_string() + "/";

    std::vector<std::string> SortedDependencies;
    SortedDependencies.reserve(Dependencies.size());
    for (const std::string& Dependency : Dependencies)
    {
        const std::filesystem::path Path(Dependency);
        const std::string Normalized = Path.lexically_normal().generic_string();
        if (Normalized == StagingRoot.generic_string() ||
            Normalized.rfind(StagingPrefix, 0) == 0)
            continue;
        if (!std::filesystem::exists(Path))
            continue;
        SortedDependencies.push_back(Dependency);
    }

    std::sort(SortedDependencies.begin(), SortedDependencies.end());
    SortedDependencies.erase(
        std::unique(SortedDependencies.begin(), SortedDependencies.end()),
        SortedDependencies.end());

    std::ostringstream Content;
    Content << EscapeDependencyPath(DependencyTarget) << ":";
    for (const std::string& Dependency : SortedDependencies)
        Content << ' ' << EscapeDependencyPath(Dependency);
    Content << '\n';
    WriteFileIfChanged(DependencyFile, Content.str());
}

void Generate(
    const std::string& ModuleName,
    const std::filesystem::path& Output,
    const std::filesystem::path& GeneratedDirectory,
    const std::vector<std::filesystem::path>& Headers,
    const std::vector<std::string>& CompilerArguments,
    const std::filesystem::path& DependencyFile,
    const std::string& DependencyTarget)
{
    struct FReflectedHeader
    {
        std::filesystem::path Path;
        FDiscoveredTypes Types;
    };
    std::vector<FReflectedHeader> ReflectedHeaders;
    std::unordered_set<std::string> SeenClasses;
    std::unordered_set<std::string> SeenStructs;
    std::unordered_set<std::string> SeenEnums;
    std::unordered_set<std::string> SidecarNames;
    std::vector<std::filesystem::path> Sidecars;
    std::filesystem::create_directories(GeneratedDirectory);

    // All intermediate files live outside the published output directory.
    // A failed parse therefore cannot overwrite the last known-good generated files.
    const std::filesystem::path StagingDirectory = GeneratedDirectory / ".HeaderToolStaging";
    std::filesystem::remove_all(StagingDirectory);
    std::filesystem::create_directories(StagingDirectory);

    // Do not manufacture sidecars for every header in a module. Existing
    // modules can contain unrelated headers with identical basenames; only
    // headers that explicitly include their generated sidecar participate.
    struct FSidecarHeader
    {
        std::filesystem::path Header;
        std::filesystem::path Sidecar;
    };
    std::vector<FSidecarHeader> SidecarHeaders;
    std::unordered_map<std::string, std::vector<std::filesystem::path>> SidecarOwners;
    for (const std::filesystem::path& Header : Headers)
    {
        const auto Sidecar = GetGeneratedHeaderPath(Header, StagingDirectory);
        const std::string Name = Sidecar.filename().generic_string();

        const std::string HeaderContent = ReadFile(Header);
        if (HeaderContent.find(Name) == std::string::npos)
            continue;

        SidecarOwners[Name].push_back(Header);
        SidecarHeaders.push_back({Header, Sidecar});
    }

    // A generated directory is flat, and both headers include the same sidecar
    // spelling. Two headers can therefore not share one sidecar basename; the
    // body macro would have to know which header included it, which is not
    // observable at preprocessing time. Fail early with the conflicting paths.
    for (const auto& Entry : SidecarOwners)
    {
        if (Entry.second.size() < 2)
            continue;

        std::ostringstream Message;
        Message << "Generated sidecar name collision for '" << Entry.first
                << "': ";
        for (size_t Index = 0; Index < Entry.second.size(); ++Index)
        {
            if (Index)
                Message << ", ";
            Message << "'" << Entry.second[Index].generic_string() << "'";
        }
        Message << ". Rename one header or move it to another module; a flat "
                   "generated directory cannot host two sidecars with the same name.";
        throw std::runtime_error(Message.str());
    }

    // Seed all sidecars before parsing: reflected headers may include them.
    for (const FSidecarHeader& Entry : SidecarHeaders)
    {
        const std::string Name = Entry.Sidecar.filename().generic_string();
        SidecarNames.insert(Name);
        WriteFileIfChanged(Entry.Sidecar,
            "// Temporary HeaderTool bootstrap.\n"
            "#ifdef GENERATED\n#undef GENERATED\n#endif\n"
            "#define GENERATED()\n");
        Sidecars.push_back(Entry.Sidecar);
    }

    std::vector<std::string> ParseArguments = CompilerArguments;
    ParseArguments.insert(ParseArguments.begin(), std::filesystem::absolute(StagingDirectory).generic_string());
    ParseArguments.insert(ParseArguments.begin(), "-I");

    const std::vector<std::filesystem::path> IncludeDirectories =
        GetIncludeDirectories(ParseArguments);
    std::unordered_map<std::string, FScannedHeader> ScannedHeaders;

    std::vector<std::filesystem::path> CandidateHeaders;
    CandidateHeaders.reserve(Headers.size());
    for (const std::filesystem::path& Header : Headers)
    {
        // Reflection macros are frequently reached through an alias such as
        // `#define MY_MODULE_CLASS RCLASS`. Resolve aliases through the same
        // include graph Clang will use before deciding a header is irrelevant.
        std::unordered_set<std::string> VisitedHeaders;
        std::vector<FReflectionMacroDefinition> Definitions;
        CollectReflectionMacroDefinitions(
            Header, IncludeDirectories, ScannedHeaders, VisitedHeaders, Definitions);

        std::unordered_map<std::string, std::string> HeaderAliasKinds;
        const std::unordered_map<std::string, bool> Aliases =
            ResolveReflectionAliases(Definitions, HeaderAliasKinds);
        if (HasReflectionDeclarations(Header, Aliases))
            CandidateHeaders.push_back(Header);
    }

    // Parse all candidate headers in one module-level frontend invocation.
    std::unordered_set<std::string> Dependencies;
    std::vector<FDiscoveredTypes> Discovered =
        DiscoverTypes(CandidateHeaders, ParseArguments, Dependencies);

    // Explicit module headers are dependencies even when they contain no
    // reflection declarations; adding a declaration must retrigger the tool.
    for (const std::filesystem::path& Header : Headers)
    {
        std::error_code Error;
        const std::filesystem::path Canonical =
            std::filesystem::weakly_canonical(Header, Error);
        if (!Error)
            Dependencies.insert(Canonical.generic_string());
    }
    for (size_t Index = 0; Index < CandidateHeaders.size(); ++Index)
    {
        const std::filesystem::path& Header = CandidateHeaders[Index];
        FDiscoveredTypes& Types = Discovered[Index];

        for (const std::string& ClassName : Types.Classes)
        {
            if (!SeenClasses.insert(ClassName).second)
            {
                throw std::runtime_error(
                    "Duplicate reflected class '" + ClassName +
                    "' discovered in module '" + ModuleName + "'.");
            }
        }

        for (const std::string& StructName : Types.Structs)
        {
            if (!SeenStructs.insert(StructName).second)
                throw std::runtime_error(
                    "Duplicate reflected struct '" + StructName +
                    "' discovered in module '" + ModuleName + "'.");
        }

        for (const auto& Enum : Types.EnumValues)
        {
            if (!SeenEnums.insert(Enum.first).second)
                throw std::runtime_error(
                    "Duplicate reflected enum '" + Enum.first +
                    "' discovered in module '" + ModuleName + "'.");
        }

        if (!Types.Classes.empty() || !Types.Structs.empty() ||
            !Types.Interfaces.empty() || !Types.EnumValues.empty())
            ReflectedHeaders.push_back({Header, std::move(Types)});
    }

    auto MakeFileId = [](const std::filesystem::path& Header)
    {
        std::string Id = Header.stem().string();
        for (char& Character : Id)
            if (!std::isalnum(static_cast<unsigned char>(Character)) && Character != '_')
                Character = '_';
        return Id;
    };
    for (const auto& Sidecar : Sidecars)
    {
        const std::string FileId = MakeFileId(Sidecar);
        std::ostringstream Content;
        Content << "// Generated by TelosReflectionHeaderTool. Do not edit.\n";
        Content << "#ifdef GENERATED\n#undef GENERATED\n#endif\n";
        Content << "#ifdef TELOS_CURRENT_GENERATED_FILE\n#undef TELOS_CURRENT_GENERATED_FILE\n#endif\n";
        Content << "#define TELOS_CURRENT_GENERATED_FILE " << FileId << "\n";
        Content << "#define TELOS_GENERATED_BODY_EXPAND_IMPL(File, Line) TELOS_GENERATED_BODY_##File##_##Line\n";
        Content << "#define TELOS_GENERATED_BODY_EXPAND(File, Line) TELOS_GENERATED_BODY_EXPAND_IMPL(File, Line)\n";
        for (const FReflectedHeader& Entry : ReflectedHeaders)
        {
            const std::string HeaderStem = Sidecar.stem().string().substr(
                0, Sidecar.stem().string().size() - std::string(".generated").size());
            if (Entry.Path.stem().string() != HeaderStem)
                continue;
            for (const FGeneratedBodyDefinition& Body : Entry.Types.BodyDefinitions)
                Content << "#define TELOS_GENERATED_BODY_" << FileId << "_" << Body.Line
                        << " " << Body.Declaration << "\n";
        }
        Content << "#define GENERATED() TELOS_GENERATED_BODY_EXPAND(TELOS_CURRENT_GENERATED_FILE, __LINE__)\n";
        WriteFileIfChanged(StagingDirectory / Sidecar.filename(), Content.str());
    }

    if (!Output.parent_path().empty())
        std::filesystem::create_directories(Output.parent_path());

    std::ostringstream Generated;
    Generated << "// Generated by TelosReflectionHeaderTool. Do not edit.\n";
    Generated << "// Module: " << ModuleName << "\n";

    bool HasClasses = false;
    bool HasStructs = false;
    bool HasEnums = false;
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        HasClasses = HasClasses || !Entry.Types.Classes.empty();
        HasStructs = HasStructs || !Entry.Types.Structs.empty();
        HasEnums = HasEnums || !Entry.Types.EnumValues.empty();
    }
    if (HasClasses)
        Generated << "#include \"Object/Object.h\"\n";
    if (HasClasses || HasStructs || HasEnums)
        Generated << "#include \"TypeRegistration.h\"\n";

    for (const auto& Entry : ReflectedHeaders)
    {
        const std::string IncludePath =
            std::filesystem::absolute(Entry.Path).generic_string();

        Generated << "#include \"" << EscapeCppString(IncludePath) << "\"\n";
    }

    auto EmitMetadataExpression = [](const std::vector<FMetadataDefinition>& Metadata)
    {
        std::ostringstream Expression;
        Expression << "MakeMetadata({";
        for (size_t Index = 0; Index < Metadata.size(); ++Index)
        {
            if (Index) Expression << ", ";
            Expression << "FMetadataEntry{FString(\"" << EscapeCppString(Metadata[Index].Name)
                       << "\"), FString(\"" << EscapeCppString(Metadata[Index].Value)
                       << "\")}";
        }
        Expression << "})";
        return Expression.str();
    };

    auto EmitMemberDescriptor = [&](const FReflectedMemberDefinition& Member, bool bClass)
    {
        std::ostringstream Descriptor;
        const std::string& Owner = Member.Owner;
        if (Member.Kind == FReflectedMemberDefinition::EKind::Property)
        {
            Descriptor << "MakeProperty<" << Owner << ", &" << Owner << "::" << Member.Name
                       << ">(\"" << EscapeCppString(Member.DisplayName) << "\", \"" << Owner
                       << "\", \"" << Member.Name << "\")";
        }
        else if (Member.IsOverloaded)
        {
            Descriptor << (bClass ? "MakeOwnedOverloadFunction<" : "MakeOverloadFunction<")
                       << Owner << ", static_cast<" << Member.Signature << ">(&"
                       << Owner << "::" << Member.Name << ")>(\""
                       << EscapeCppString(Member.DisplayName) << "\", QualifiedTypeName<"
                       << Owner << ">(), \"" << Member.Name << "\", \""
                       << EscapeCppString(Member.Signature) << "\")";
        }
        else
        {
            Descriptor << (bClass ? "MakeOwnedFunction<" : "MakeFunction<")
                       << Owner << ", &" << Owner << "::" << Member.Name << ">(\""
                       << EscapeCppString(Member.DisplayName) << "\", QualifiedTypeName<"
                       << Owner << ">(), \"" << Member.Name << "\")";
        }
        const std::string Result = Descriptor.str();
        return Member.Metadata.empty()
            ? Result
            : "WithMetadata(" + Result + ", " + EmitMetadataExpression(Member.Metadata) + ")";
    };

    std::unordered_map<const FReflectedMemberDefinition*, std::string> GeneratedAccessors;
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        std::vector<std::string> OwnersWithGeneratedAccess;
        for (const FReflectedMemberDefinition& Member : Entry.Types.Members)
        {
            if (Member.UsesGeneratedAccess &&
                std::find(OwnersWithGeneratedAccess.begin(), OwnersWithGeneratedAccess.end(),
                          Member.Owner) == OwnersWithGeneratedAccess.end())
                OwnersWithGeneratedAccess.push_back(Member.Owner);
        }
        std::sort(OwnersWithGeneratedAccess.begin(), OwnersWithGeneratedAccess.end());

        for (const std::string& Owner : OwnersWithGeneratedAccess)
        {
            Generated << "template<> struct TGeneratedReflectionAccess<" << Owner << "> {\n";
            size_t AccessorIndex = 0;
            for (const FReflectedMemberDefinition& Member : Entry.Types.Members)
            {
                if (Member.Owner != Owner || !Member.UsesGeneratedAccess)
                    continue;
                const std::string AccessorName = "GetMember_" + std::to_string(AccessorIndex++);
                GeneratedAccessors.emplace(&Member, AccessorName);
                Generated << "static auto " << AccessorName << "() { return "
                          << EmitMemberDescriptor(Member, Member.IsClass) << "; }\n";
            }
            Generated << "};\n";
        }
    }

    size_t ClassMetadataIndex = 0;
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        for (const std::string& ClassName : Entry.Types.Classes)
        {
            const auto Metadata = Entry.Types.TypeMetadata.find(ClassName);
            if (Metadata == Entry.Types.TypeMetadata.end() || Metadata->second.empty())
                continue;
            Generated << "static const bool GReflectedClassMetadata_" << ClassMetadataIndex++
                      << " = TClassReflection<" << ClassName << ">::SetMetadata("
                      << EmitMetadataExpression(Metadata->second) << ");\n";
        }
    }

    size_t ClassMemberIndex = 0;
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        for (const std::string& ClassName : Entry.Types.Classes)
        {
            for (const FReflectedMemberDefinition& Member : Entry.Types.Members)
            {
                if (!Member.IsClass || Member.Owner != ClassName)
                    continue;
                Generated << "static const bool GReflectedClassMember_" << ClassMemberIndex++
                          << " = TClassReflection<" << ClassName << ">::"
                          << (Member.Kind == FReflectedMemberDefinition::EKind::Property
                                  ? "AddProperty(" : "AddFunction(")
                          << "TGeneratedReflectionAccess<" << ClassName << ">::"
                          << GeneratedAccessors.at(&Member) << "());\n";
            }
        }
    }

    // Register reflected classes in base-before-derived order. Header discovery is
    // grouped by header and sorted by name, neither of which represents C++ inheritance
    // order. Keep the original discovery order as the stable tie-breaker for unrelated
    // classes, while deferring a class until its reflected superclass has registered.
    std::vector<std::pair<std::string, std::string>> PendingClassRegistrations;
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        for (const std::string& ClassName : Entry.Types.Classes)
        {
            const auto Super = Entry.Types.ClassSuperNames.find(ClassName);
            PendingClassRegistrations.emplace_back(
                ClassName,
                Super == Entry.Types.ClassSuperNames.end() ? std::string() : Super->second);
        }
    }

    std::unordered_set<std::string> RegisteredClassNames;
    while (!PendingClassRegistrations.empty())
    {
        bool bMadeProgress = false;
        std::vector<std::pair<std::string, std::string>> DeferredRegistrations;
        DeferredRegistrations.reserve(PendingClassRegistrations.size());

        for (const auto& Registration : PendingClassRegistrations)
        {
            const std::string& ClassName = Registration.first;
            const std::string& SuperName = Registration.second;
            const bool bSuperIsPending = std::any_of(
                PendingClassRegistrations.begin(),
                PendingClassRegistrations.end(),
                [&SuperName](const auto& Candidate)
                {
                    return Candidate.first == SuperName;
                });

            if (!SuperName.empty() && bSuperIsPending &&
                RegisteredClassNames.find(SuperName) == RegisteredClassNames.end())
            {
                DeferredRegistrations.push_back(Registration);
                continue;
            }

            Generated << "REGISTER_OBJECT_CLASS(" << ClassName << ")\n";
            RegisteredClassNames.insert(ClassName);
            bMadeProgress = true;
        }

        if (!bMadeProgress)
        {
            std::ostringstream Message;
            Message << "Could not order reflected class registrations in module '"
                    << ModuleName << "' because their superclass dependencies contain a cycle:";
            for (const auto& Registration : DeferredRegistrations)
                Message << " " << Registration.first << " : " << Registration.second << ";";
            throw std::runtime_error(Message.str());
        }

        PendingClassRegistrations = std::move(DeferredRegistrations);
    }

    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        for (const std::string& InterfaceName : Entry.Types.Interfaces)
            Generated << "// Reflected interface: " << InterfaceName << "\n";
    }


    // Emit nested enum registrations alongside struct registrations. The enumerator
    // expression is qualified by Clang, preserving scoped and unscoped enum spelling.
    size_t EnumIndex = 0;
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        std::vector<std::string> EnumNames;
        EnumNames.reserve(Entry.Types.EnumValues.size());
        for (const auto& Enum : Entry.Types.EnumValues)
            EnumNames.push_back(Enum.first);
        std::sort(EnumNames.begin(), EnumNames.end());

        for (const std::string& EnumName : EnumNames)
        {
            const auto& Enum = Entry.Types.EnumValues.at(EnumName);
            Generated << "static const auto GReflectedEnumRegistration_" << EnumIndex++ << " = "
                      << "RegisterReflectedTypeWithMetadata<" << EnumName << ">(FString(\""
                      << EscapeCppString(ModuleName) << "\"), ETypeKind::Enum, \""
                      << EnumName << "\", ";
            const auto EnumMetadata = Entry.Types.TypeMetadata.find(EnumName);
            Generated << (EnumMetadata == Entry.Types.TypeMetadata.end()
                ? "FMetadata{}" : EmitMetadataExpression(EnumMetadata->second));
            for (const std::string& Enumerator : Enum)
            {
                const size_t Split = Enumerator.rfind("::");
                const std::string EnumeratorName = Split == std::string::npos
                    ? Enumerator : Enumerator.substr(Split + 2);
                Generated << ", MakeEnumValue<" << EnumName << ">(\""
                          << EscapeCppString(EnumeratorName) << "\", static_cast<"
                          << EnumName << ">(" << Enumerator << "))";
            }
            Generated << ");\n";
        }
    }

    size_t StructIndex = 0;
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        for (const std::string& StructName : Entry.Types.Structs)
        {
            std::vector<std::string> Descriptors;
            for (const FReflectedMemberDefinition& Member : Entry.Types.Members)
            {
                if (Member.IsClass || Member.Owner != StructName)
                    continue;
                const auto Accessor = GeneratedAccessors.find(&Member);
                if (Accessor != GeneratedAccessors.end())
                    Descriptors.push_back(
                        "TGeneratedReflectionAccess<" + StructName + ">::" +
                        Accessor->second + "()");
                else
                    Descriptors.push_back(EmitMemberDescriptor(Member, false));
            }

            Generated << "static const auto GReflectedStructRegistration_" << StructIndex++ << " = "
                      << "RegisterReflectedTypeWithMetadata<" << StructName << ">(FString(\""
                      << EscapeCppString(ModuleName) << "\"), ETypeKind::Struct, \"" << StructName
                      << "\", ";
            const auto TypeMetadata = Entry.Types.TypeMetadata.find(StructName);
            Generated << (TypeMetadata == Entry.Types.TypeMetadata.end()
                ? "FMetadata{}" : EmitMetadataExpression(TypeMetadata->second));
            for (const std::string& Descriptor : Descriptors)
                Generated << ", " << Descriptor;
            Generated << ");\n";
        }
    }

    const std::string GeneratedSource = Generated.str();
    const std::filesystem::path StagedOutput = StagingDirectory / Output.filename();
    WriteFileIfChanged(StagedOutput, GeneratedSource);

    // Publish only after every header parsed and every output was generated.
    // Each replacement is atomic, so readers see either the previous complete
    // file or the new complete file, never a truncated intermediate write.
    for (const std::filesystem::path& Sidecar : Sidecars)
    {
        const std::filesystem::path StagedSidecar = StagingDirectory / Sidecar.filename();
        const std::filesystem::path PublishedSidecar =
            GeneratedDirectory / Sidecar.filename();
        if (std::filesystem::exists(PublishedSidecar) &&
            ReadFile(PublishedSidecar) == ReadFile(StagedSidecar))
            continue;
        ReplaceFile(StagedSidecar, PublishedSidecar);
    }
    if (!std::filesystem::exists(Output) || ReadFile(Output) != GeneratedSource)
        ReplaceFile(StagedOutput, Output);

    // The generated directory is module-owned. Reconcile sidecars only after
    // successful publication, so failed parses preserve the previous outputs.
    RemoveStaleGeneratedSidecars(GeneratedDirectory, SidecarNames);

    // Publish the transitive include set so the build system can rerun this
    // command when any shared header the generated source actually depends on
    // changes, not only when the explicit module headers do.
    WriteDependencyFile(
        DependencyFile,
        DependencyTarget.empty() ? Output.generic_string() : DependencyTarget,
        Dependencies,
        StagingDirectory);

    std::filesystem::remove_all(StagingDirectory);
}

// A prebuilt tool is distributed without an LLVM installation. Locate the
// Clang builtin headers relative to the executable, or use the environment's
// explicit override, so the workspace does not have to pass -resource-dir.
bool IsClangResourceDirectory(const std::filesystem::path& Directory)
{
    std::error_code Error;
    return std::filesystem::is_regular_file(Directory / "include" / "stddef.h", Error);
}

std::string FindClangResourceDirectory(const char* Argv0)
{
    if (const char* Environment = std::getenv("TELOS_CLANG_RESOURCE_DIR"))
    {
        if (IsClangResourceDirectory(Environment))
            return Environment;
    }

#ifdef CLANG_RESOURCE_DIR
    if (IsClangResourceDirectory(CLANG_RESOURCE_DIR))
        return CLANG_RESOURCE_DIR;
#endif

    const std::string MainExecutable =
        llvm::sys::fs::getMainExecutable(Argv0, nullptr);
    if (MainExecutable.empty())
        return {};

    const std::filesystem::path ExecutableDirectory =
        std::filesystem::path(MainExecutable).parent_path();

    // Distributable layout: the tool and its builtin headers travel together.
    if (IsClangResourceDirectory(ExecutableDirectory / "clang-resource"))
        return (ExecutableDirectory / "clang-resource").string();

    // Source builds and ordinary installs place headers under lib/clang/<ver>.
    const std::vector<std::filesystem::path> ResourceRoots = {
        ExecutableDirectory / "lib" / "clang",
        ExecutableDirectory.parent_path() / "lib" / "clang",
    };
    for (const std::filesystem::path& Root : ResourceRoots)
    {
        std::error_code Error;
        if (!std::filesystem::is_directory(Root, Error))
            continue;

        for (std::filesystem::directory_iterator Iterator(Root, Error), End;
             !Error && Iterator != End; Iterator.increment(Error))
        {
            if (IsClangResourceDirectory(Iterator->path()))
                return Iterator->path().string();
        }
    }

    const std::string Default = clang::CompilerInvocation::GetResourcesPath(
        Argv0, reinterpret_cast<void*>(&FindClangResourceDirectory));
    if (IsClangResourceDirectory(Default))
        return Default;

    return {};
}

void AddClangResourceArguments(std::vector<std::string>& Arguments, const char* Argv0)
{
    for (const std::string& Argument : Arguments)
    {
        if (Argument == "-resource-dir" || Argument.rfind("-resource-dir=", 0) == 0)
            return;
    }

    const std::string ResourceDirectory = FindClangResourceDirectory(Argv0);
    if (ResourceDirectory.empty())
        return;

    // Clang's builtin headers must precede the host compiler's implicit system
    // headers. In particular, GCC's intrinsic headers reference builtins Clang
    // does not implement, so they must not win the -isystem ordering.
    Arguments.insert(Arguments.begin(), {
        "-resource-dir=" + ResourceDirectory,
        "-isystem",
        ResourceDirectory + "/include",
    });
}
}

int main(int Argc, char** Argv)
{
    try
    {
        std::string ModuleName;
        std::filesystem::path Output;
        std::filesystem::path GeneratedDirectory;
        std::filesystem::path DependencyFile;
        std::string DependencyTarget;
        std::vector<std::filesystem::path> Headers;
        std::vector<std::string> CompilerArguments = {
            "-std=c++20",
            "-fsyntax-only",
            "-x",
            "c++",
            "-Wno-unknown-attributes",
            // Reflection needs declaration/type information, not RTM's
            // architecture-specific SIMD implementation. Keep the AST parse
            // independent of Clang's x86 intrinsic resource headers; real
            // engine compilation retains the target's normal RTM SIMD mode.
            "-DRTM_NO_INTRINSICS"
        };

#if defined(__linux__)
        // GCC's Linux C++ driver enables GNU libc feature visibility by default.
        // buildASTFromCodeWithArgs bypasses that driver, so reproduce the macro
        // explicitly; otherwise glibc hides _POSIX_SEM_VALUE_MAX from libstdc++.
        CompilerArguments.emplace_back("-D_GNU_SOURCE");
        // libstdc++ 13's semaphore implementation falls back to this POSIX
        // minimum when the platform's <limits.h> does not expose SEM_VALUE_MAX.
        // Define the standardized minimum explicitly because LibTooling does
        // not invoke the host compiler driver to reproduce its feature setup.
        CompilerArguments.emplace_back("-D_POSIX_SEM_VALUE_MAX=32767");
        // The checked-in Linux HeaderTool targets x86-64. LibTooling does not
        // inherit the host driver's target feature defaults, so explicitly
        // enable MMX before parsing Clang's x86 intrinsic headers used by RTM.
        CompilerArguments.emplace_back("-mmmx");
#endif

        for (int Index = 1; Index < Argc; ++Index)
        {
            const std::string Argument = Argv[Index];

            if (Argument == "--module" && Index + 1 < Argc)
                ModuleName = Argv[++Index];
            else if (Argument == "--output" && Index + 1 < Argc)
                Output = Argv[++Index];
            else if (Argument == "--generated-dir" && Index + 1 < Argc)
                GeneratedDirectory = Argv[++Index];
            else if (Argument == "--dependency-file" && Index + 1 < Argc)
                DependencyFile = Argv[++Index];
            else if (Argument == "--dependency-target" && Index + 1 < Argc)
                DependencyTarget = Argv[++Index];
            else if (Argument == "--header" && Index + 1 < Argc)
                Headers.emplace_back(Argv[++Index]);
            else if (Argument == "--include-dir" && Index + 1 < Argc)
            {
                CompilerArguments.emplace_back("-I");
                CompilerArguments.emplace_back(Argv[++Index]);
            }
            else if (Argument.rfind("--include-dir=", 0) == 0)
            {
                const std::string IncludeDirectory = Argument.substr(14);
                if (!IncludeDirectory.empty())
                {
                    CompilerArguments.emplace_back("-I");
                    CompilerArguments.emplace_back(IncludeDirectory);
                }
            }
            else if (Argument == "--system-include-dir" && Index + 1 < Argc)
            {
                CompilerArguments.emplace_back("-isystem");
                CompilerArguments.emplace_back(Argv[++Index]);
            }
            else if (Argument == "--define" && Index + 1 < Argc)
                CompilerArguments.emplace_back("-D" + std::string(Argv[++Index]));
            else if (Argument.rfind("--define=", 0) == 0)
            {
                const std::string Definition = Argument.substr(9);
                if (!Definition.empty())
                    CompilerArguments.emplace_back("-D" + Definition);
            }
            else if (Argument == "--clang-arg" && Index + 1 < Argc)
                CompilerArguments.emplace_back(Argv[++Index]);
            else if (Argument == "--help")
            {
                std::cout
                    << "Usage: TelosReflectionHeaderTool --module <name> "
                       "--output <file> --generated-dir <directory> [--header <file>]... "
                       "[--dependency-file <file>] [--dependency-target <target>] "
                       "[--include-dir <dir>]... [--system-include-dir <dir>]... [--define <definition>]... "
                       "[--clang-arg <argument>]...\n";
                return 0;
            }
            else
                throw std::runtime_error(
                    "Unknown or incomplete argument: " + Argument);
        }

        if (ModuleName.empty() || Output.empty() || GeneratedDirectory.empty())
            throw std::runtime_error("--module, --output and --generated-dir are required.");

        // Source builds receive -resource-dir from CMake when a matching
        // Clang installation is available. Prebuilt distributions do not ship
        // Clang's resource headers; they use the host toolchain include paths.
        AddClangResourceArguments(CompilerArguments, Argv[0]);

        Generate(ModuleName, Output, GeneratedDirectory, Headers, CompilerArguments,
                 DependencyFile, DependencyTarget);
        return 0;
    }
    catch (const std::exception& Error)
    {
        std::cerr << "[TelosReflectionHeaderTool] "
                  << Error.what() << '\n';
        return 1;
    }
}
