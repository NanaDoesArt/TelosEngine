#include <clang/AST/ASTContext.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Tooling/Tooling.h>

#include <algorithm>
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

struct FClassVisitor final
    : clang::RecursiveASTVisitor<FClassVisitor>
{
    FClassVisitor(clang::ASTContext& Context, const std::filesystem::path& Header)
        : Sources(Context.getSourceManager())
        , TargetHeader(std::filesystem::weakly_canonical(Header))
    {
    }

    bool VisitCXXRecordDecl(const clang::CXXRecordDecl* Record)
    {
        if (!Record->isThisDeclarationADefinition())
            return true;

        // Attributes may be attached to an earlier redeclaration depending on
        // how the declaration annotation is spelled/expanded. Inspect the full
        // redeclaration chain and use the attribute's location (not the class
        // keyword's location) to associate it with the input header.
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

                const clang::SourceLocation ExpansionLocation =
                    Sources.getExpansionLoc(Annotation->getLocation());
                const llvm::StringRef ExpansionFilename =
                    Sources.getFilename(ExpansionLocation);
                if (ExpansionFilename.empty() ||
                    std::filesystem::weakly_canonical(ExpansionFilename.str()) != TargetHeader)
                    continue;

                const std::string QualifiedName = Record->getQualifiedNameAsString();
                if (!QualifiedName.empty())
                    Classes.push_back(QualifiedName);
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

        // RCLASS is defined in an engine header but expanded in the user's class
        // header. The declaration's spelling location may therefore point into
        // Object.h; use its expansion location to identify the annotated header.
        const clang::SourceLocation ExpansionLocation =
            Sources.getExpansionLoc(Declaration->getLocation());

        const llvm::StringRef ExpansionFilename =
            Sources.getFilename(ExpansionLocation);
        if (ExpansionFilename.empty() ||
            std::filesystem::weakly_canonical(ExpansionFilename.str()) != TargetHeader)
            return true;

        const auto* Record =
            llvm::dyn_cast<clang::CXXRecordDecl>(Declaration->getDeclContext());

        if (!Record || !Record->isThisDeclarationADefinition())
            return true;

        const std::string QualifiedName = Record->getQualifiedNameAsString();
        if (!QualifiedName.empty())
            Classes.push_back(QualifiedName);

        return true;
    }

    clang::SourceManager& Sources;
    std::filesystem::path TargetHeader;
    std::vector<std::string> Classes;
};

std::vector<std::string> DiscoverClasses(
    const std::filesystem::path& Header,
    const std::vector<std::string>& CompilerArguments)
{
    // Parse the header as an include in a synthetic translation unit rather
    // than as the main file. This matches normal C++ compilation semantics and
    // avoids -Wpragma-once-outside-header for every reflected header.
    const std::string HeaderPath =
        std::filesystem::absolute(Header).generic_string();
    const std::string Source = "#include \"" + HeaderPath + "\"\n";
    const std::string VirtualFileName = HeaderPath + ".reflection.cpp";

    std::unique_ptr<clang::ASTUnit> AST =
        clang::tooling::buildASTFromCodeWithArgs(
            Source,
            CompilerArguments,
            VirtualFileName);

    if (!AST)
        throw std::runtime_error(
            "Clang could not build an AST for '" + Header.string() + "'.");

    if (AST->getDiagnostics().hasErrorOccurred())
        throw std::runtime_error(
            "Clang reported parse errors in '" + Header.string() + "'.");

    FClassVisitor Visitor(AST->getASTContext(), Header);
    Visitor.TraverseDecl(AST->getASTContext().getTranslationUnitDecl());

    std::sort(Visitor.Classes.begin(), Visitor.Classes.end());
    Visitor.Classes.erase(
        std::unique(Visitor.Classes.begin(), Visitor.Classes.end()),
        Visitor.Classes.end());

    return Visitor.Classes;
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
        else
            Result.push_back(Character);
    }

    return Result;
}

void Generate(
    const std::string& ModuleName,
    const std::filesystem::path& Output,
    const std::vector<std::filesystem::path>& Headers,
    const std::vector<std::string>& CompilerArguments)
{
    std::vector<std::pair<std::filesystem::path, std::vector<std::string>>> ReflectedHeaders;
    std::unordered_set<std::string> SeenClasses;

    for (const std::filesystem::path& Header : Headers)
    {
        std::vector<std::string> Classes =
            DiscoverClasses(Header, CompilerArguments);

        for (const std::string& ClassName : Classes)
        {
            if (!SeenClasses.insert(ClassName).second)
            {
                throw std::runtime_error(
                    "Duplicate reflected class '" + ClassName +
                    "' discovered in module '" + ModuleName + "'.");
            }
        }

        if (!Classes.empty())
            ReflectedHeaders.emplace_back(Header, std::move(Classes));
    }

    if (!Output.parent_path().empty())
        std::filesystem::create_directories(Output.parent_path());

    std::ostringstream Generated;
    Generated << "// Generated by TelosReflectionHeaderTool. Do not edit.\n";
    Generated << "// Module: " << ModuleName << "\n";

    if (!ReflectedHeaders.empty())
        Generated << "#include \"Object/Object.h\"\n";

    for (const auto& Entry : ReflectedHeaders)
    {
        const std::string IncludePath =
            std::filesystem::absolute(Entry.first).generic_string();

        Generated << "#include \"" << EscapeCppString(IncludePath) << "\"\n";
    }

    for (const auto& Entry : ReflectedHeaders)
    {
        for (const std::string& ClassName : Entry.second)
            Generated << "REGISTER_OBJECT_CLASS(" << ClassName << ")\n";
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
                       "--output <file> [--header <file>]... "
                       "[--include-dir <dir>]... [--system-include-dir <dir>]... [--define <definition>]... "
                       "[--clang-arg <argument>]...\n";
                return 0;
            }
            else
                throw std::runtime_error(
                    "Unknown or incomplete argument: " + Argument);
        }

        if (ModuleName.empty() || Output.empty())
            throw std::runtime_error("--module and --output are required.");

        Generate(ModuleName, Output, Headers, CompilerArguments);
        return 0;
    }
    catch (const std::exception& Error)
    {
        std::cerr << "[TelosReflectionHeaderTool] "
                  << Error.what() << '\n';
        return 1;
    }
}
