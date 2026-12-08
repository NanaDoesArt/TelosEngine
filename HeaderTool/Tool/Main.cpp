#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace
{
struct FToken { std::string Text; };
enum class EScopeKind { Namespace, Type, Other };
struct FScope { EScopeKind Kind; std::string Name; };
struct FPendingScope { EScopeKind Kind; std::string Name; };

std::string ReadFile(const std::filesystem::path& Path)
{
    std::ifstream Input(Path, std::ios::binary);
    if (!Input) throw std::runtime_error("Could not open header: " + Path.string());
    std::ostringstream Buffer;
    Buffer << Input.rdbuf();
    return Buffer.str();
}

std::string StripDirectives(const std::string& Source)
{
    std::string Result;
    Result.reserve(Source.size());
    bool AtLineStart = true;
    bool InDirective = false;
    bool Continued = false;
    for (std::size_t I = 0; I < Source.size(); ++I)
    {
        const char C = Source[I];
        if (AtLineStart && !InDirective)
        {
            std::size_t P = I;
            while (P < Source.size() && (Source[P] == ' ' || Source[P] == '\t' || Source[P] == '\r')) ++P;
            InDirective = P < Source.size() && Source[P] == '#';
        }
        if (InDirective)
        {
            Result.push_back(C == '\n' ? '\n' : ' ');
            if (C == '\n')
            {
                std::size_t P = I;
                if (P > 0 && Source[P - 1] == '\r') --P;
                Continued = P > 0 && Source[P - 1] == '\\';
                AtLineStart = true;
                if (!Continued) InDirective = false;
            }
            else AtLineStart = false;
        }
        else
        {
            Result.push_back(C);
            AtLineStart = C == '\n';
        }
    }
    return Result;
}

std::vector<FToken> Tokenize(const std::string& Input)
{
    const std::string Source = StripDirectives(Input);
    std::vector<FToken> Out;
    for (std::size_t I = 0; I < Source.size();)
    {
        const unsigned char C = static_cast<unsigned char>(Source[I]);
        if (std::isspace(C)) { ++I; continue; }
        if (Source[I] == '/' && I + 1 < Source.size() && Source[I + 1] == '/')
        {
            I += 2; while (I < Source.size() && Source[I] != '\n') ++I; continue;
        }
        if (Source[I] == '/' && I + 1 < Source.size() && Source[I + 1] == '*')
        {
            I += 2;
            while (I + 1 < Source.size() && !(Source[I] == '*' && Source[I + 1] == '/')) ++I;
            I = std::min(I + 2, Source.size()); continue;
        }
        if (Source[I] == '"' || Source[I] == '\'')
        {
            const char Quote = Source[I++];
            while (I < Source.size())
            {
                if (Source[I] == '\\') { I = std::min(I + 2, Source.size()); continue; }
                if (Source[I++] == Quote) break;
            }
            continue;
        }
        if (std::isalpha(C) || Source[I] == '_')
        {
            const std::size_t Start = I++;
            while (I < Source.size())
            {
                const unsigned char N = static_cast<unsigned char>(Source[I]);
                if (!std::isalnum(N) && Source[I] != '_') break;
                ++I;
            }
            Out.push_back({ Source.substr(Start, I - Start) });
            continue;
        }
        if (Source[I] == ':' && I + 1 < Source.size() && Source[I + 1] == ':')
        {
            Out.push_back({ "::" }); I += 2; continue;
        }
        Out.push_back({ Source.substr(I++, 1) });
    }
    return Out;
}

bool IsIdentifier(const std::string& S)
{
    if (S.empty() || !(std::isalpha(static_cast<unsigned char>(S[0])) || S[0] == '_')) return false;
    return std::all_of(S.begin() + 1, S.end(), [](char C)
    {
        return std::isalnum(static_cast<unsigned char>(C)) || C == '_';
    });
}

std::string Qualify(const std::vector<FScope>& Scopes, const std::string& Name)
{
    std::string Result;
    for (const FScope& Scope : Scopes)
    {
        if ((Scope.Kind == EScopeKind::Namespace || Scope.Kind == EScopeKind::Type) && !Scope.Name.empty())
        {
            if (!Result.empty()) Result += "::";
            Result += Scope.Name;
        }
    }
    if (!Result.empty()) Result += "::";
    return Result + Name;
}

std::string QualifyAnnotation(const std::vector<FScope>& Scopes, const std::string& Name)
{
    if (Name.find("::") != std::string::npos) return Name;
    auto CurrentType = std::find_if(Scopes.rbegin(), Scopes.rend(), [](const FScope& S)
    {
        return S.Kind == EScopeKind::Type;
    });
    if (CurrentType != Scopes.rend() && CurrentType->Name == Name)
    {
        std::vector<FScope> ParentScopes(Scopes.begin(), std::prev(CurrentType.base()));
        return Qualify(ParentScopes, Name);
    }
    std::vector<FScope> NamespaceScopes;
    for (const FScope& Scope : Scopes)
        if (Scope.Kind == EScopeKind::Namespace) NamespaceScopes.push_back(Scope);
    return Qualify(NamespaceScopes, Name);
}

std::vector<std::string> Discover(const std::filesystem::path& Header)
{
    const auto Tokens = Tokenize(ReadFile(Header));
    std::vector<FScope> Scopes;
    std::vector<std::string> Types;
    std::optional<FPendingScope> Pending;

    for (std::size_t I = 0; I < Tokens.size(); ++I)
    {
        const std::string& T = Tokens[I].Text;
        if (T == "namespace")
        {
            std::string Name;
            std::size_t P = I + 1;
            while (P < Tokens.size() && Tokens[P].Text != "{" &&
                   Tokens[P].Text != ";" && Tokens[P].Text != "=")
            {
                if (Tokens[P].Text != "::")
                {
                    if (!Name.empty()) Name += "::";
                    Name += Tokens[P].Text;
                }
                ++P;
            }
            if (P < Tokens.size() && Tokens[P].Text == "{")
                Pending = FPendingScope{ EScopeKind::Namespace, Name };
            continue;
        }
        if ((T == "class" || T == "struct") && (I == 0 || Tokens[I - 1].Text != "enum") &&
            I + 1 < Tokens.size() && IsIdentifier(Tokens[I + 1].Text))
        {
            Pending = FPendingScope{ EScopeKind::Type, Tokens[I + 1].Text };
            continue;
        }
        if (T == "RCLASS" && I + 1 < Tokens.size() && Tokens[I + 1].Text == "(")
        {
            std::size_t P = I + 2;
            int Depth = 1;
            std::string Argument;
            while (P < Tokens.size() && Depth > 0)
            {
                const std::string& Part = Tokens[P].Text;
                if (Part == "(") ++Depth;
                else if (Part == ")")
                {
                    --Depth;
                    if (Depth == 0) break;
                }
                if (Depth > 0) Argument += Part;
                ++P;
            }
            if (Depth != 0) throw std::runtime_error("Unterminated RCLASS annotation in " + Header.string());

            std::string TypeName;
            if (!Argument.empty()) TypeName = QualifyAnnotation(Scopes, Argument);
            else
            {
                auto It = std::find_if(Scopes.rbegin(), Scopes.rend(), [](const FScope& S)
                {
                    return S.Kind == EScopeKind::Type;
                });
                if (It == Scopes.rend())
                    throw std::runtime_error("RCLASS() is not inside a class declaration: " + Header.string());
                std::vector<FScope> ParentScopes(Scopes.begin(), std::prev(It.base()));
                TypeName = Qualify(ParentScopes, It->Name);
            }
            Types.push_back(TypeName);
            I = P;
            continue;
        }
        if (T == "{")
        {
            if (Pending) { Scopes.push_back({ Pending->Kind, Pending->Name }); Pending.reset(); }
            else Scopes.push_back({ EScopeKind::Other, {} });
        }
        else if (T == "}")
        {
            if (!Scopes.empty()) Scopes.pop_back();
            Pending.reset();
        }
        else if (T == ";") Pending.reset();
    }
    return Types;
}

std::string Escape(const std::string& S)
{
    std::string Out;
    for (char C : S)
    {
        if (C == '\\' || C == '"') Out.push_back('\\');
        if (C == '\n') Out += "\\n";
        else if (C == '\r') Out += "\\r";
        else Out.push_back(C);
    }
    return Out;
}

void Generate(const std::string& Module, const std::filesystem::path& Output,
              const std::vector<std::filesystem::path>& Headers)
{
    std::vector<std::pair<std::filesystem::path, std::vector<std::string>>> Reflected;
    std::unordered_set<std::string> Seen;
    for (const auto& Header : Headers)
    {
        auto Types = Discover(Header);
        if (Types.empty()) continue;
        for (const auto& Type : Types)
            if (!Seen.insert(Type).second)
                throw std::runtime_error("Duplicate RCLASS declaration for '" + Type + "' in module " + Module);
        Reflected.emplace_back(Header, std::move(Types));
    }

    if (!Output.parent_path().empty()) std::filesystem::create_directories(Output.parent_path());
    std::ofstream File(Output, std::ios::binary);
    if (!File) throw std::runtime_error("Could not write generated source: " + Output.string());
    File << "// Generated by TelosReflectionHeaderTool. Do not edit.\n// Module: " << Module << "\n";
    if (!Reflected.empty()) File << "#include \"Object/Object.h\"\n";
    for (const auto& Entry : Reflected)
        File << "#include \"" << Escape(std::filesystem::absolute(Entry.first).generic_string()) << "\"\n";
    for (const auto& Entry : Reflected)
        for (const auto& Type : Entry.second)
            File << "REGISTER_OBJECT_CLASS(" << Type << ")\n";
    if (!File) throw std::runtime_error("Failed writing generated source: " + Output.string());
}
}

int main(int Argc, char** Argv)
{
    try
    {
        std::string Module;
        std::filesystem::path Output;
        std::vector<std::filesystem::path> Headers;
        for (int I = 1; I < Argc; ++I)
        {
            const std::string Arg = Argv[I];
            if (Arg == "--module" && I + 1 < Argc) Module = Argv[++I];
            else if (Arg == "--output" && I + 1 < Argc) Output = Argv[++I];
            else if (Arg == "--header" && I + 1 < Argc) Headers.emplace_back(Argv[++I]);
            else if (Arg == "--help")
            {
                std::cout << "Usage: TelosReflectionHeaderTool --module <name> --output <file> [--header <file>]...\n";
                return 0;
            }
            else throw std::runtime_error("Unknown or incomplete argument: " + Arg);
        }
        if (Module.empty() || Output.empty())
            throw std::runtime_error("--module and --output are required.");
        Generate(Module, Output, Headers);
        return 0;
    }
    catch (const std::exception& Error)
    {
        std::cerr << "[TelosReflectionHeaderTool] " << Error.what() << '\n';
        return 1;
    }
}
