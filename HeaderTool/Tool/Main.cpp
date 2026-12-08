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
    explicit FClassVisitor(clang::ASTContext& Context)
        : Sources(Context.getSourceManager())
    {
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

        if (!Sources.isWrittenInMainFile(ExpansionLocation))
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
    std::vector<std::string> Classes;
};

std::vector<std::string> DiscoverClasses(
    const std::filesystem::path& Header,
    const std::vector<std::string>& CompilerArguments)
{
    const std::string Source = ReadFile(Header);
    const std::string VirtualFileName =
        std::filesystem::absolute(Header).generic_string();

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

    FClassVisitor Visitor(AST->getASTContext());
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

    std::ofstream File(Output, std::ios::binary);
    if (!File)
        throw std::runtime_error(
            "Could not write generated source: " + Output.string());

    File << "// Generated by TelosReflectionHeaderTool. Do not edit.\n";
    File << "// Module: " << ModuleName << "\n";

    if (!ReflectedHeaders.empty())
        File << "#include \"Object/Object.h\"\n";

    for (const auto& Entry : ReflectedHeaders)
    {
        const std::string IncludePath =
            std::filesystem::absolute(Entry.first).generic_string();

        File << "#include \"" << EscapeCppString(IncludePath) << "\"\n";
    }

    for (const auto& Entry : ReflectedHeaders)
    {
        for (const std::string& ClassName : Entry.second)
            File << "REGISTER_OBJECT_CLASS(" << ClassName << ")\n";
    }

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
            else if (Argument == "--define" && Index + 1 < Argc)
                CompilerArguments.emplace_back("-D" + std::string(Argv[++Index]));
            else if (Argument == "--clang-arg" && Index + 1 < Argc)
                CompilerArguments.emplace_back(Argv[++Index]);
            else if (Argument == "--help")
            {
                std::cout
                    << "Usage: TelosReflectionHeaderTool --module <name> "
                       "--output <file> [--header <file>]... "
                       "[--include-dir <dir>]... [--define <definition>]... "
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
