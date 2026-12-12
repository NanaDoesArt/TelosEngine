#include <clang/AST/ASTContext.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/AST/ASTConsumer.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/Lexer.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Tooling/Tooling.h>

#include <algorithm>
#include <cctype>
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

struct FGeneratedBodyExpansion { clang::SourceLocation Location; };
struct FGeneratedBodyDefinition { unsigned Line = 0; std::string Declaration; };
struct FReflectedMemberDefinition
{
    enum class EKind { Property, Function };
    EKind Kind = EKind::Property;
    std::string Owner, Name, DisplayName, Signature;
    bool IsClass = false, IsOverloaded = false, UsesGeneratedAccess = false;
};

struct FTypeMacroExpansion
{
    std::string Name;
    clang::SourceLocation Begin;
    clang::SourceLocation End;
};

struct FDiscoveredTypes
{
    std::vector<std::string> Classes;
    std::vector<std::string> Structs;
    std::vector<std::string> Interfaces;
    std::vector<FGeneratedBodyDefinition> BodyDefinitions;
    std::vector<FReflectedMemberDefinition> Members;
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

            bool Invalid = false;
            const llvm::StringRef Buffer =
                Sources.getBufferData(Sources.getFileID(RecordLocation), &Invalid);
            if (Invalid || EndOffset > Buffer.size() || RecordOffset > Buffer.size())
                continue;

            bool WhitespaceOnly = true;
            for (unsigned Offset = EndOffset; Offset < RecordOffset; ++Offset)
            {
                if (!std::isspace(static_cast<unsigned char>(Buffer[Offset])))
                {
                    WhitespaceOnly = false;
                    break;
                }
            }
            if (!WhitespaceOnly)
                continue;

            const std::string Name = Record->getQualifiedNameAsString();
            if (!Name.empty())
            {
                if (Expansion.Name == "RCLASS")
                    HeaderTypes.Classes.push_back(Name);
                else if (Expansion.Name == "RSTRUCT")
                    HeaderTypes.Structs.push_back(Name);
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
        const bool IsClass = std::find(HeaderTypes.Classes.begin(), HeaderTypes.Classes.end(), RecordName) != HeaderTypes.Classes.end();
        const bool IsInterface = std::find(HeaderTypes.Interfaces.begin(), HeaderTypes.Interfaces.end(), RecordName) != HeaderTypes.Interfaces.end();
        const bool IsStruct = std::find(HeaderTypes.Structs.begin(), HeaderTypes.Structs.end(), RecordName) != HeaderTypes.Structs.end();
        if (IsClass || IsInterface || IsStruct)
        {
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

        const bool IsClass = std::find(HeaderTypes.Classes.begin(), HeaderTypes.Classes.end(),
            Owner->getQualifiedNameAsString()) != HeaderTypes.Classes.end();
        const bool UsesGeneratedAccess = IsClass || HasGeneratedBody(Owner);
        if (!IsClass && IsNonPublicMember(Field->getAccess(), Owner) && !UsesGeneratedAccess)
            throw std::runtime_error(
                "Non-public reflected member '" + Owner->getQualifiedNameAsString() +
                "::" + Field->getNameAsString() +
                "' requires GENERATED() inside its RSTRUCT body.");

        FReflectedMemberDefinition Member;
        Member.Kind = FReflectedMemberDefinition::EKind::Property;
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

    bool IsClassRecord(const clang::CXXRecordDecl* Record) const
    {
        const clang::SourceLocation RecordLocation =
            Sources.getExpansionLoc(Record->getBeginLoc());
        if (RecordLocation.isInvalid())
            return false;
        const unsigned RecordOffset = Sources.getFileOffset(RecordLocation);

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

            bool Invalid = false;
            const llvm::StringRef Buffer =
                Sources.getBufferData(Sources.getFileID(RecordLocation), &Invalid);
            if (Invalid || RecordOffset > Buffer.size())
                continue;

            bool WhitespaceOnly = true;
            for (unsigned Offset = EndOffset; Offset < RecordOffset; ++Offset)
            {
                if (!std::isspace(static_cast<unsigned char>(Buffer[Offset])))
                {
                    WhitespaceOnly = false;
                    break;
                }
            }
            if (WhitespaceOnly)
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

            bool Invalid = false;
            const llvm::StringRef Buffer =
                Sources.getBufferData(Sources.getFileID(RecordLocation), &Invalid);
            if (Invalid || RecordOffset > Buffer.size())
                continue;

            bool WhitespaceOnly = true;
            for (unsigned Offset = EndOffset; Offset < RecordOffset; ++Offset)
            {
                if (!std::isspace(static_cast<unsigned char>(Buffer[Offset])))
                {
                    WhitespaceOnly = false;
                    break;
                }
            }
            if (WhitespaceOnly)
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

struct FReflectionParseState
{
    std::vector<std::filesystem::path> Headers;
    std::unordered_set<std::string> CandidateHeaderPaths;
    std::vector<FTypeMacroExpansion> TypeMacros;
    std::vector<FGeneratedBodyExpansion> GeneratedBodies;
    std::vector<FDiscoveredTypes> Results;
    bool RequiresIsolatedParsing = false;
    bool Parsed = false;
};

class FReflectionPPCallbacks final : public clang::PPCallbacks
{
public:
    FReflectionPPCallbacks(FReflectionParseState& State, clang::SourceManager& Sources)
        : ParseState(State), Sources(Sources) {}

    void MacroDefined(const clang::Token& MacroName,
                      const clang::MacroDirective*) override
    {
        MarkCandidateHeaderMacroMutation(MacroName.getLocation());
    }

    void MacroUndefined(const clang::Token& MacroName,
                        const clang::MacroDefinition&,
                        const clang::MacroDirective*) override
    {
        MarkCandidateHeaderMacroMutation(MacroName.getLocation());
    }

    void MacroExpands(const clang::Token& MacroName,
                      const clang::MacroDefinition&,
                      clang::SourceRange Range,
                      const clang::MacroArgs*) override
    {
        const clang::IdentifierInfo* Identifier = MacroName.getIdentifierInfo();
        if (Identifier &&
            (Identifier->getName() == "RCLASS" ||
             Identifier->getName() == "RSTRUCT" ||
             Identifier->getName() == "RINTERFACE"))
            ParseState.TypeMacros.push_back({
                Identifier->getName().str(), MacroName.getLocation(), Range.getEnd()});
        else if (Identifier && Identifier->getName() == "GENERATED")
            ParseState.GeneratedBodies.push_back({MacroName.getLocation()});
    }

private:
    void MarkCandidateHeaderMacroMutation(clang::SourceLocation Location)
    {
        Location = Sources.getSpellingLoc(Location);
        if (Location.isInvalid())
            return;

        const llvm::StringRef Filename = Sources.getFilename(Location);
        if (Filename.empty())
            return;

        const std::string CanonicalPath =
            std::filesystem::weakly_canonical(Filename.str()).generic_string();
        if (ParseState.CandidateHeaderPaths.count(CanonicalPath) != 0)
            ParseState.RequiresIsolatedParsing = true;
    }

    FReflectionParseState& ParseState;
    clang::SourceManager& Sources;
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
            std::make_unique<FReflectionPPCallbacks>(ParseState, Compiler.getSourceManager()));
        return std::make_unique<FReflectionASTConsumer>(ParseState);
    }

private:
    FReflectionParseState& ParseState;
};

bool HasReflectionDeclarations(const std::filesystem::path& Header)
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
        if (Token != "RCLASS" && Token != "RSTRUCT" &&
            Token != "RINTERFACE" && Token != "RCLASS_LEGACY" &&
            Token != "RINTERFACE_LEGACY" &&
            Token != "TELOS_REFLECTION_CLASS_ANNOTATION")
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

        if (Token == "TELOS_REFLECTION_CLASS_ANNOTATION" ||
            (Lookahead < Content.size() && Content[Lookahead] == '('))
            return true;
    }

    return false;
}

std::vector<FDiscoveredTypes> DiscoverTypes(
    const std::vector<std::filesystem::path>& Headers,
    const std::vector<std::string>& CompilerArguments)
{
    if (Headers.empty())
        return {};

    auto ParseHeaders = [&](const std::vector<std::filesystem::path>& InputHeaders)
    {
        FReflectionParseState State;
        State.Headers = InputHeaders;
        for (const std::filesystem::path& Header : InputHeaders)
            State.CandidateHeaderPaths.insert(
                std::filesystem::weakly_canonical(Header).generic_string());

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
            Result += "\n";
        else if (Character == '\r')
            Result += "\\r";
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

void Generate(
    const std::string& ModuleName,
    const std::filesystem::path& Output,
    const std::filesystem::path& GeneratedDirectory,
    const std::vector<std::filesystem::path>& Headers,
    const std::vector<std::string>& CompilerArguments)
{
    struct FReflectedHeader
    {
        std::filesystem::path Path;
        FDiscoveredTypes Types;
    };
    std::vector<FReflectedHeader> ReflectedHeaders;
    std::unordered_set<std::string> SeenClasses;
    std::unordered_set<std::string> SeenStructs;
    std::unordered_set<std::string> SidecarNames;
    std::vector<std::filesystem::path> Sidecars;
    std::filesystem::create_directories(GeneratedDirectory);

    // All intermediate files live outside the published output directory.
    // A failed parse therefore cannot overwrite the last known-good generated files.
    const std::filesystem::path StagingDirectory = GeneratedDirectory / ".HeaderToolStaging";
    std::filesystem::remove_all(StagingDirectory);
    std::filesystem::create_directories(StagingDirectory);

    // Seed all sidecars before parsing: reflected headers may include them.
    for (const std::filesystem::path& Header : Headers)
    {
        const auto Sidecar = GetGeneratedHeaderPath(Header, StagingDirectory);

        // Do not manufacture sidecars for every header in a module. Existing
        // modules can contain unrelated headers with identical basenames; only
        // headers that explicitly include their generated sidecar participate.
        const std::string HeaderContent = ReadFile(Header);
        if (HeaderContent.find(Sidecar.filename().generic_string()) == std::string::npos)
            continue;

        const std::string Name = Sidecar.filename().generic_string();
        if (!SidecarNames.insert(Name).second)
            throw std::runtime_error("Duplicate generated sidecar basename: " + Name);
        WriteFileIfChanged(Sidecar,
            "// Temporary HeaderTool bootstrap.\n"
            "#ifdef GENERATED\n#undef GENERATED\n#endif\n"
            "#define GENERATED()\n");
        Sidecars.push_back(Sidecar);
    }

    std::vector<std::string> ParseArguments = CompilerArguments;
    ParseArguments.insert(ParseArguments.begin(), std::filesystem::absolute(StagingDirectory).generic_string());
    ParseArguments.insert(ParseArguments.begin(), "-I");

    std::vector<std::filesystem::path> CandidateHeaders;
    CandidateHeaders.reserve(Headers.size());
    for (const std::filesystem::path& Header : Headers)
        if (HasReflectionDeclarations(Header))
            CandidateHeaders.push_back(Header);

    // Parse all candidate headers in one module-level frontend invocation.
    std::vector<FDiscoveredTypes> Discovered =
        DiscoverTypes(CandidateHeaders, ParseArguments);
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

        if (!Types.Classes.empty() || !Types.Structs.empty() ||
            !Types.Interfaces.empty())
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
    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        HasClasses = HasClasses || !Entry.Types.Classes.empty();
        HasStructs = HasStructs || !Entry.Types.Structs.empty();
    }
    if (HasClasses)
        Generated << "#include \"Object/Object.h\"\n";
    if (HasClasses || HasStructs)
        Generated << "#include \"TypeRegistration.h\"\n";

    for (const auto& Entry : ReflectedHeaders)
    {
        const std::string IncludePath =
            std::filesystem::absolute(Entry.Path).generic_string();

        Generated << "#include \"" << EscapeCppString(IncludePath) << "\"\n";
    }

    auto EmitMemberDescriptor = [](const FReflectedMemberDefinition& Member, bool bClass)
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
        return Descriptor.str();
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

    for (const auto& Entry : ReflectedHeaders)
    {
        for (const std::string& ClassName : Entry.Types.Classes)
            Generated << "REGISTER_OBJECT_CLASS(" << ClassName << ")\n";
    }

    for (const FReflectedHeader& Entry : ReflectedHeaders)
    {
        for (const std::string& InterfaceName : Entry.Types.Interfaces)
            Generated << "// Reflected interface: " << InterfaceName << "\n";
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

            Generated << "static const auto GReflectedStructRegistration_" << StructIndex++ << " = ";
            if (Descriptors.empty())
            {
                Generated << "RREFLECT_TYPE(" << StructName << ", \"" 
                          << EscapeCppString(ModuleName) << "\");\n";
            }
            else
            {
                Generated << "RREFLECT_TYPE_WITH_MEMBERS(" << StructName << ", \""
                          << EscapeCppString(ModuleName) << "\", ETypeKind::Struct";
                for (const std::string& Descriptor : Descriptors)
                    Generated << ", " << Descriptor;
                Generated << ");\n";
            }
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
    std::filesystem::remove_all(StagingDirectory);
}
}

int main(int Argc, char** Argv)
{
    try
    {
        std::string ModuleName;
        std::filesystem::path Output;
        std::filesystem::path GeneratedDirectory;
        std::vector<std::filesystem::path> Headers;
        std::vector<std::string> CompilerArguments = {
            "-std=c++20",
            "-fsyntax-only",
            "-x",
            "c++",
            "-Wno-unknown-attributes"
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
            else if (Argument == "--header" && Index + 1 < Argc)
                Headers.emplace_back(Argv[++Index]);
            else if (Argument == "--include-dir" && Index + 1 < Argc)
            {
                CompilerArguments.emplace_back("-I");
                CompilerArguments.emplace_back(Argv[++Index]);
            }
            else if (Argument == "--system-include-dir" && Index + 1 < Argc)
            {
                CompilerArguments.emplace_back("-isystem");
                CompilerArguments.emplace_back(Argv[++Index]);
            }
            else if (Argument == "--define" && Index + 1 < Argc)
                CompilerArguments.emplace_back("-D" + std::string(Argv[++Index]));
            else if (Argument == "--clang-arg" && Index + 1 < Argc)
                CompilerArguments.emplace_back(Argv[++Index]);
            else if (Argument == "--help")
            {
                std::cout
                    << "Usage: TelosReflectionHeaderTool --module <name> "
                       "--output <file> --generated-dir <directory> [--header <file>]... "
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

        Generate(ModuleName, Output, GeneratedDirectory, Headers, CompilerArguments);
        return 0;
    }
    catch (const std::exception& Error)
    {
        std::cerr << "[TelosReflectionHeaderTool] "
                  << Error.what() << '\n';
        return 1;
    }
}
