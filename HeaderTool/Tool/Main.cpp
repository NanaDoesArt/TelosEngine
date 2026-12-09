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
#include <unordered_set>
#include <utility>
#include <vector>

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

struct FTypeMacroExpansion
{
    std::string Name;
    clang::SourceLocation Begin;
    clang::SourceLocation End;
};

struct FClassVisitor final : clang::RecursiveASTVisitor<FClassVisitor>
{
    FClassVisitor(clang::ASTContext& Context,
                  const std::filesystem::path& Header,
                  const std::vector<FTypeMacroExpansion>& MacroExpansions)
        : Sources(Context.getSourceManager())
        , TargetHeader(std::filesystem::weakly_canonical(Header))
        , TypeMacros(MacroExpansions)
    {
    }

    bool VisitCXXRecordDecl(const clang::CXXRecordDecl* Record)
    {
        if (!Record->isThisDeclarationADefinition())
            return true;

        const clang::SourceLocation RecordLocation =
            Sources.getExpansionLoc(Record->getBeginLoc());
        const llvm::StringRef Filename = Sources.getFilename(RecordLocation);
        if (Filename.empty() ||
            std::filesystem::weakly_canonical(Filename.str()) != TargetHeader)
            return true;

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
                    Classes.push_back(Name);
                else if (Expansion.Name == "RSTRUCT")
                    Structs.push_back(Name);
                else if (Expansion.Name == "RINTERFACE")
                    Interfaces.push_back(Name);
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
                const llvm::StringRef AnnotationFilename = Sources.getFilename(Location);
                if (AnnotationFilename.empty() ||
                    std::filesystem::weakly_canonical(AnnotationFilename.str()) != TargetHeader)
                    continue;
                const std::string Name = Record->getQualifiedNameAsString();
                if (!Name.empty())
                    Classes.push_back(Name);
                return true;
            }
        }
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
        const llvm::StringRef Filename = Sources.getFilename(Location);
        if (Filename.empty() ||
            std::filesystem::weakly_canonical(Filename.str()) != TargetHeader)
            return true;
        const auto* Record =
            llvm::dyn_cast<clang::CXXRecordDecl>(Declaration->getDeclContext());
        if (!Record || !Record->isThisDeclarationADefinition())
            return true;
        const std::string Name = Record->getQualifiedNameAsString();
        if (!Name.empty())
            Classes.push_back(Name);
        return true;
    }

    clang::SourceManager& Sources;
    std::filesystem::path TargetHeader;
    const std::vector<FTypeMacroExpansion>& TypeMacros;
    std::vector<std::string> Classes;
    std::vector<std::string> Structs;
    std::vector<std::string> Interfaces;
};

struct FReflectionParseState
{
    std::filesystem::path Header;
    std::vector<FTypeMacroExpansion> TypeMacros;
    std::vector<std::string> Classes;
    std::vector<std::string> Structs;
    std::vector<std::string> Interfaces;
};

class FReflectionPPCallbacks final : public clang::PPCallbacks
{
public:
    explicit FReflectionPPCallbacks(FReflectionParseState& State) : ParseState(State) {}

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
    }

private:
    FReflectionParseState& ParseState;
};

class FReflectionASTConsumer final : public clang::ASTConsumer
{
public:
    explicit FReflectionASTConsumer(FReflectionParseState& State) : ParseState(State) {}

    void HandleTranslationUnit(clang::ASTContext& Context) override
    {
        FClassVisitor Visitor(Context, ParseState.Header, ParseState.TypeMacros);
        Visitor.TraverseDecl(Context.getTranslationUnitDecl());
        ParseState.Classes = std::move(Visitor.Classes);
        ParseState.Structs = std::move(Visitor.Structs);
        ParseState.Interfaces = std::move(Visitor.Interfaces);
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
            std::make_unique<FReflectionPPCallbacks>(ParseState));
        return std::make_unique<FReflectionASTConsumer>(ParseState);
    }

private:
    FReflectionParseState& ParseState;
};

struct FDiscoveredTypes
{
    std::vector<std::string> Classes;
    std::vector<std::string> Structs;
    std::vector<std::string> Interfaces;
};

FDiscoveredTypes DiscoverTypes(
    const std::filesystem::path& Header,
    const std::vector<std::string>& CompilerArguments)
{
    const std::string HeaderPath = std::filesystem::absolute(Header).generic_string();
    const std::string Source = "#include \"" + HeaderPath + "\"\n";
    const std::string VirtualFileName = HeaderPath + ".reflection.cpp";

    FReflectionParseState State;
    State.Header = Header;
    const bool Parsed = clang::tooling::runToolOnCodeWithArgs(
        std::make_unique<FReflectionFrontendAction>(State),
        Source, CompilerArguments, VirtualFileName);
    if (!Parsed)
        throw std::runtime_error(
            "Clang could not parse reflected header '" + Header.string() + "'.");

    auto SortUnique = [](std::vector<std::string>& Names)
    {
        std::sort(Names.begin(), Names.end());
        Names.erase(std::unique(Names.begin(), Names.end()), Names.end());
    };
    SortUnique(State.Classes);
    SortUnique(State.Structs);
    SortUnique(State.Interfaces);
    return {std::move(State.Classes), std::move(State.Structs),
            std::move(State.Interfaces)};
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

void WriteFileIfChanged(const std::filesystem::path& Path, const std::string& Content)
{
    if (!Path.parent_path().empty())
        std::filesystem::create_directories(Path.parent_path());
    if (std::filesystem::exists(Path) && ReadFile(Path) == Content)
        return;
    std::ofstream File(Path, std::ios::binary | std::ios::trunc);
    if (!File)
        throw std::runtime_error("Could not write generated file: " + Path.string());
    File.write(Content.data(), static_cast<std::streamsize>(Content.size()));
    if (!File)
        throw std::runtime_error("Failed while writing generated file: " + Path.string());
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

    // Seed all sidecars before parsing: reflected headers may include them.
    for (const std::filesystem::path& Header : Headers)
    {
        const auto Sidecar = GetGeneratedHeaderPath(Header, GeneratedDirectory);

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
    ParseArguments.emplace_back("-I");
    ParseArguments.emplace_back(std::filesystem::absolute(GeneratedDirectory).generic_string());

    for (const std::filesystem::path& Header : Headers)
    {
        FDiscoveredTypes Types = DiscoverTypes(Header, ParseArguments);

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

    const std::string SidecarContent =
        "// Generated by TelosReflectionHeaderTool. Do not edit.\n"
        "#ifdef GENERATED\n#undef GENERATED\n#endif\n"
        "#define GENERATED()\n";
    for (const auto& Sidecar : Sidecars)
        WriteFileIfChanged(Sidecar, SidecarContent);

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
    if (HasStructs)
        Generated << "#include \"TypeRegistration.h\"\n";

    for (const auto& Entry : ReflectedHeaders)
    {
        const std::string IncludePath =
            std::filesystem::absolute(Entry.Path).generic_string();

        Generated << "#include \"" << EscapeCppString(IncludePath) << "\"\n";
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
            Generated << "static const auto GReflectedStructRegistration_"
                      << StructIndex++ << " = RREFLECT_TYPE("
                      << StructName << ", \"" << EscapeCppString(ModuleName)
                      << "\");\n";
        }
    }

    const std::string GeneratedSource = Generated.str();
    if (std::filesystem::exists(Output) &&
        ReadFile(Output) == GeneratedSource)
        return;

    std::ofstream File(Output, std::ios::binary | std::ios::trunc);
    if (!File)
        throw std::runtime_error(
            "Could not write generated source: " + Output.string());

    File.write(GeneratedSource.data(),
        static_cast<std::streamsize>(GeneratedSource.size()));
    if (!File)
        throw std::runtime_error(
            "Failed while writing generated source: " + Output.string());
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
