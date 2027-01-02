#include "Markup/SurfaceMarkupFrontend.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    struct FMarkupNode
    {
        bool bText = false;
        std::string Name;
        std::string Value;
        std::vector<std::pair<std::string, std::string>> Attributes;
        std::vector<FMarkupNode> Children;
    };

    std::string Trim(std::string_view Value)
    {
        std::size_t Begin = 0;
        while (Begin < Value.size()
            && std::isspace(static_cast<unsigned char>(Value[Begin])))
            ++Begin;

        std::size_t End = Value.size();
        while (End > Begin
            && std::isspace(static_cast<unsigned char>(Value[End - 1])))
            --End;

        return std::string(Value.substr(Begin, End - Begin));
    }

    std::string ToLower(std::string Value)
    {
        for (char& Character : Value)
            Character = static_cast<char>(
                std::tolower(static_cast<unsigned char>(Character)));
        return Value;
    }

    bool EndsWithInsensitive(std::string_view Value, std::string_view Suffix)
    {
        if (Value.size() < Suffix.size())
            return false;
        const std::size_t Offset = Value.size() - Suffix.size();
        for (std::size_t Index = 0; Index < Suffix.size(); ++Index)
        {
            if (std::tolower(static_cast<unsigned char>(Value[Offset + Index]))
                != std::tolower(static_cast<unsigned char>(Suffix[Index])))
                return false;
        }
        return true;
    }

    bool IsNameStart(char Character)
    {
        const unsigned char Value = static_cast<unsigned char>(Character);
        return std::isalpha(Value) || Character == '_';
    }

    bool IsNameCharacter(char Character)
    {
        const unsigned char Value = static_cast<unsigned char>(Character);
        return IsNameStart(Character) || std::isdigit(Value)
            || Character == '-' || Character == '.';
    }

    void AppendUtf8(uint32_t CodePoint, std::string& Out)
    {
        if (CodePoint <= 0x7Fu)
            Out.push_back(static_cast<char>(CodePoint));
        else if (CodePoint <= 0x7FFu)
        {
            Out.push_back(static_cast<char>(0xC0u | (CodePoint >> 6)));
            Out.push_back(static_cast<char>(0x80u | (CodePoint & 0x3Fu)));
        }
        else if (CodePoint <= 0xFFFFu)
        {
            Out.push_back(static_cast<char>(0xE0u | (CodePoint >> 12)));
            Out.push_back(static_cast<char>(0x80u | ((CodePoint >> 6) & 0x3Fu)));
            Out.push_back(static_cast<char>(0x80u | (CodePoint & 0x3Fu)));
        }
        else
        {
            Out.push_back(static_cast<char>(0xF0u | (CodePoint >> 18)));
            Out.push_back(static_cast<char>(0x80u | ((CodePoint >> 12) & 0x3Fu)));
            Out.push_back(static_cast<char>(0x80u | ((CodePoint >> 6) & 0x3Fu)));
            Out.push_back(static_cast<char>(0x80u | (CodePoint & 0x3Fu)));
        }
    }

    bool DecodeEntities(
        std::string_view Encoded,
        std::string& Out,
        std::string& Error)
    {
        Out.clear();
        for (std::size_t Index = 0; Index < Encoded.size(); ++Index)
        {
            const char Character = Encoded[Index];
            if (Character == '<')
            {
                Error = "XML text and attribute values cannot contain an unescaped '<'.";
                return false;
            }

            if (Character != '&')
            {
                const unsigned char Value = static_cast<unsigned char>(Character);
                if (Value == 0 || (Value < 0x20u && Value != '\t'
                    && Value != '\n' && Value != '\r'))
                {
                    Error = "XML contains a character that is not allowed in document content.";
                    return false;
                }
                Out.push_back(Character);
                continue;
            }

            const std::size_t End = Encoded.find(';', Index + 1);
            if (End == std::string_view::npos)
            {
                Error = "XML entity reference is missing its terminating ';'.";
                return false;
            }

            const std::string_view Entity = Encoded.substr(Index + 1, End - Index - 1);
            if (Entity == "amp") Out.push_back('&');
            else if (Entity == "lt") Out.push_back('<');
            else if (Entity == "gt") Out.push_back('>');
            else if (Entity == "quot") Out.push_back('"');
            else if (Entity == "apos") Out.push_back('\'');
            else if (!Entity.empty() && Entity.front() == '#')
            {
                uint32_t CodePoint = 0;
                std::size_t Start = 1;
                int Base = 10;
                if (Start < Entity.size()
                    && (Entity[Start] == 'x' || Entity[Start] == 'X'))
                {
                    ++Start;
                    Base = 16;
                }
                if (Start >= Entity.size())
                {
                    Error = "XML character reference is empty.";
                    return false;
                }

                for (; Start < Entity.size(); ++Start)
                {
                    const char DigitCharacter = Entity[Start];
                    uint32_t Digit = 0;
                    if (DigitCharacter >= '0' && DigitCharacter <= '9')
                        Digit = static_cast<uint32_t>(DigitCharacter - '0');
                    else if (Base == 16 && DigitCharacter >= 'a' && DigitCharacter <= 'f')
                        Digit = static_cast<uint32_t>(DigitCharacter - 'a' + 10);
                    else if (Base == 16 && DigitCharacter >= 'A' && DigitCharacter <= 'F')
                        Digit = static_cast<uint32_t>(DigitCharacter - 'A' + 10);
                    else
                    {
                        Error = "XML character reference contains an invalid digit.";
                        return false;
                    }

                    if (CodePoint > (0x10FFFFu - Digit) / static_cast<uint32_t>(Base))
                    {
                        Error = "XML character reference is outside the Unicode range.";
                        return false;
                    }
                    CodePoint = CodePoint * static_cast<uint32_t>(Base) + Digit;
                }

                if (CodePoint == 0 || CodePoint > 0x10FFFFu
                    || (CodePoint >= 0xD800u && CodePoint <= 0xDFFFu)
                    || (CodePoint < 0x20u && CodePoint != 0x09u
                        && CodePoint != 0x0Au && CodePoint != 0x0Du))
                {
                    Error = "XML character reference is not a valid XML character.";
                    return false;
                }
                AppendUtf8(CodePoint, Out);
            }
            else
            {
                Error = "XML entity '&" + std::string(Entity) + ";' is not defined.";
                return false;
            }

            Index = End;
        }
        return true;
    }

    class FXmlParser
    {
    public:
        explicit FXmlParser(const FString& Xml)
            : Source(Xml.CStr())
        {
            if (Source.size() >= 3
                && static_cast<unsigned char>(Source[0]) == 0xEFu
                && static_cast<unsigned char>(Source[1]) == 0xBBu
                && static_cast<unsigned char>(Source[2]) == 0xBFu)
                Position = 3;
        }

        bool Parse(FMarkupNode& OutRoot, std::string& OutError)
        {
            Error = &OutError;
            SkipWhitespace();
            if (StartsWith("<?xml"))
            {
                const std::size_t End = Source.find("?>", Position + 5);
                if (End == std::string::npos)
                    return Fail("XML declaration is not terminated.");
                Position = End + 2;
            }

            SkipMisc();
            if (StartsWith("<!DOCTYPE") || StartsWith("<!doctype"))
                return Fail("Document type declarations are not supported.");

            if (!ParseElement(OutRoot))
                return false;

            SkipMisc();
            if (Position != Source.size())
                return Fail("Unexpected content follows the document root.");
            return true;
        }

    private:
        bool StartsWith(std::string_view Token) const
        {
            return Source.compare(Position, Token.size(), Token) == 0;
        }

        bool Fail(const std::string& Message)
        {
            if (Error)
                *Error = "XML parse error at byte " + std::to_string(Position)
                    + ": " + Message;
            return false;
        }

        void SkipWhitespace()
        {
            while (Position < Source.size()
                && std::isspace(static_cast<unsigned char>(Source[Position])))
                ++Position;
        }

        bool SkipComment()
        {
            if (!StartsWith("<!--"))
                return false;
            const std::size_t End = Source.find("-->", Position + 4);
            if (End == std::string::npos)
            {
                Fail("Comment is not terminated.");
                return false;
            }
            Position = End + 3;
            return true;
        }

        void SkipMisc()
        {
            for (;;)
            {
                SkipWhitespace();
                if (!StartsWith("<!--"))
                    return;
                if (!SkipComment())
                    return;
            }
        }

        bool ParseName(std::string& OutName)
        {
            if (Position >= Source.size() || !IsNameStart(Source[Position]))
                return Fail("Expected an XML name.");

            const std::size_t Begin = Position++;
            while (Position < Source.size()
                && IsNameCharacter(Source[Position]))
                ++Position;

            OutName.assign(Source.data() + Begin, Position - Begin);
            if (OutName.find(':') != std::string::npos)
                return Fail("XML namespaces are not part of the Surface document profile.");
            return true;
        }

        bool ParseElement(FMarkupNode& OutNode)
        {
            if (Position >= Source.size() || Source[Position] != '<'
                || StartsWith("</"))
                return Fail("Expected an element start tag.");
            if (StartsWith("<!") || StartsWith("<?"))
                return Fail("Declarations and processing instructions are not supported here.");

            ++Position;
            if (!ParseName(OutNode.Name))
                return false;

            for (;;)
            {
                SkipWhitespace();
                if (StartsWith("/>"))
                {
                    Position += 2;
                    return true;
                }
                if (StartsWith(">"))
                {
                    ++Position;
                    break;
                }

                std::string AttributeName;
                if (!ParseName(AttributeName))
                    return false;

                for (const auto& Existing : OutNode.Attributes)
                {
                    if (Existing.first == AttributeName)
                        return Fail("Duplicate attribute '" + AttributeName + "'.");
                }

                SkipWhitespace();
                if (Position >= Source.size() || Source[Position] != '=')
                    return Fail("Expected '=' after attribute '" + AttributeName + "'.");
                ++Position;
                SkipWhitespace();

                if (Position >= Source.size()
                    || (Source[Position] != '"' && Source[Position] != '\''))
                    return Fail("Attribute values must be quoted.");
                const char Quote = Source[Position++];
                const std::size_t ValueBegin = Position;
                while (Position < Source.size() && Source[Position] != Quote)
                    ++Position;
                if (Position >= Source.size())
                    return Fail("Attribute value is not terminated.");

                std::string Value;
                std::string DecodeError;
                if (!DecodeEntities(
                        std::string_view(Source).substr(ValueBegin, Position - ValueBegin),
                        Value,
                        DecodeError))
                {
                    return Fail(DecodeError);
                }
                ++Position;
                OutNode.Attributes.emplace_back(
                    std::move(AttributeName), std::move(Value));
            }

            for (;;)
            {
                if (Position >= Source.size())
                    return Fail("Element '" + OutNode.Name + "' is not closed.");

                if (StartsWith("</"))
                {
                    Position += 2;
                    std::string ClosingName;
                    if (!ParseName(ClosingName))
                        return false;
                    SkipWhitespace();
                    if (Position >= Source.size() || Source[Position] != '>')
                        return Fail("Expected '>' after closing tag.");
                    ++Position;
                    if (ClosingName != OutNode.Name)
                        return Fail("Closing tag '</" + ClosingName
                            + ">' does not match '<" + OutNode.Name + ">'.");
                    return true;
                }

                if (StartsWith("<!--"))
                {
                    if (!SkipComment())
                        return false;
                    continue;
                }

                if (StartsWith("<![CDATA["))
                {
                    const std::size_t End = Source.find("]]>", Position + 9);
                    if (End == std::string::npos)
                        return Fail("CDATA section is not terminated.");
                    FMarkupNode TextNode;
                    TextNode.bText = true;
                    TextNode.Value.assign(
                        Source.data() + Position + 9, End - Position - 9);
                    OutNode.Children.emplace_back(std::move(TextNode));
                    Position = End + 3;
                    continue;
                }

                if (StartsWith("<!"))
                    return Fail("Declarations are not allowed inside document content.");
                if (StartsWith("<?"))
                    return Fail("Processing instructions are not part of the Surface profile.");

                if (Source[Position] == '<')
                {
                    FMarkupNode Child;
                    if (!ParseElement(Child))
                        return false;
                    OutNode.Children.emplace_back(std::move(Child));
                    continue;
                }

                const std::size_t Begin = Position;
                while (Position < Source.size() && Source[Position] != '<')
                    ++Position;

                FMarkupNode TextNode;
                TextNode.bText = true;
                std::string DecodeError;
                if (!DecodeEntities(
                        std::string_view(Source).substr(Begin, Position - Begin),
                        TextNode.Value,
                        DecodeError))
                {
                    return Fail(DecodeError);
                }
                if (!TextNode.Value.empty())
                    OutNode.Children.emplace_back(std::move(TextNode));
            }
        }

        std::string Source;
        std::size_t Position = 0;
        std::string* Error = nullptr;
    };

    const std::vector<std::string_view>& GetSupportedElements()
    {
        static const std::vector<std::string_view> Elements = {
            "a", "b", "br", "button", "div", "em", "h1", "h2", "h3",
            "h4", "h5", "h6", "hr", "i", "img", "input", "label",
            "li", "ol", "option", "p", "select", "small", "span",
            "strong", "textarea", "ul"
        };
        return Elements;
    }

    const std::vector<std::string_view>& GetGlobalAttributes()
    {
        static const std::vector<std::string_view> Attributes = {
            "id", "class", "title", "style", "tabindex", "role"
        };
        return Attributes;
    }

    const std::vector<std::string_view>& GetCssProperties()
    {
        static const std::vector<std::string_view> Properties = {
            "align-content", "align-items", "align-self",
            "background", "background-color",
            "border-bottom", "border-bottom-color",
            "border-bottom-left-radius", "border-bottom-right-radius",
            "border-bottom-style", "border-bottom-width",
            "border-color", "border-left", "border-left-color",
            "border-left-style", "border-left-width", "border-radius",
            "border-right", "border-right-color", "border-right-style",
            "border-right-width", "border-top",
            "border-top-color", "border-top-left-radius",
            "border-top-right-radius", "border-top-style",
            "border-top-width", "border-width",
            "bottom", "box-sizing", "color", "cursor", "display",
            "flex", "flex-basis", "flex-direction", "flex-grow",
            "flex-shrink", "flex-wrap", "font-family", "font-size",
            "font-style", "font-weight", "height", "justify-content",
            "left", "letter-spacing", "line-height", "margin",
            "margin-bottom", "margin-left", "margin-right", "margin-top",
            "max-height", "max-width", "min-height", "min-width",
            "opacity", "overflow", "overflow-x", "overflow-y",
            "padding", "padding-bottom", "padding-left", "padding-right",
            "padding-top", "pointer-events", "position", "right",
            "tab-index", "text-align", "text-decoration", "text-transform",
            "top", "transform", "transition", "vertical-align",
            "visibility", "white-space", "width", "word-break", "z-index"
        };
        return Properties;
    }

    bool Contains(const std::vector<std::string_view>& Values, std::string_view Value)
    {
        return std::find(Values.begin(), Values.end(), Value) != Values.end();
    }

    const std::string* FindAttribute(const FMarkupNode& Node, std::string_view Name)
    {
        for (const auto& Attribute : Node.Attributes)
            if (Attribute.first == Name)
                return &Attribute.second;
        return nullptr;
    }

    bool ValidateDeclarations(std::string_view Source, std::string& Error)
    {
        std::size_t Begin = 0;
        char Quote = 0;
        int ParenthesisDepth = 0;
        for (std::size_t Index = 0; Index <= Source.size(); ++Index)
        {
            const char Character = Index < Source.size() ? Source[Index] : ';';
            if (Quote)
            {
                if (Character == '\\' && Index + 1 < Source.size())
                {
                    ++Index;
                    continue;
                }
                if (Character == Quote)
                    Quote = 0;
                continue;
            }

            if (Character == '"' || Character == '\'')
            {
                Quote = Character;
                continue;
            }
            if (Character == '(')
                ++ParenthesisDepth;
            else if (Character == ')')
            {
                if (ParenthesisDepth == 0)
                {
                    Error = "CSS declaration has an unmatched ')'.";
                    return false;
                }
                --ParenthesisDepth;
            }

            if (Character != ';' || ParenthesisDepth != 0)
                continue;

            const std::string Declaration = Trim(Source.substr(Begin, Index - Begin));
            Begin = Index + 1;
            if (Declaration.empty())
                continue;

            const std::size_t Colon = Declaration.find(':');
            if (Colon == std::string::npos)
            {
                Error = "CSS declaration '" + Declaration + "' is missing ':'.";
                return false;
            }

            const std::string Property = ToLower(Trim(
                std::string_view(Declaration).substr(0, Colon)));
            const std::string Value = Trim(
                std::string_view(Declaration).substr(Colon + 1));
            if (Property.empty() || Value.empty())
            {
                Error = "CSS declarations require both a property and a value.";
                return false;
            }
            if (!Contains(GetCssProperties(), Property))
            {
                Error = "CSS property '" + Property
                    + "' is not supported by the Surface CSS profile.";
                return false;
            }
        }

        if (Quote)
        {
            Error = "CSS declaration contains an unterminated quoted value.";
            return false;
        }
        if (ParenthesisDepth != 0)
        {
            Error = "CSS declaration contains an unterminated function value.";
            return false;
        }
        return true;
    }

    bool ValidateSelector(std::string_view Selector, std::string& Error)
    {
        const std::string Clean = Trim(Selector);
        if (Clean.empty())
        {
            Error = "CSS selector cannot be empty.";
            return false;
        }

        bool bExpectingSimpleSelector = true;
        bool bWhitespaceBeforeCombinator = false;
        bool bExplicitCombinatorPending = false;
        for (std::size_t Index = 0; Index < Clean.size(); ++Index)
        {
            const char Character = Clean[Index];
            if (std::isspace(static_cast<unsigned char>(Character)))
            {
                if (!bExpectingSimpleSelector)
                {
                    bExpectingSimpleSelector = true;
                    bWhitespaceBeforeCombinator = true;
                }
                continue;
            }

            if (Character == '>' || Character == '+' || Character == '~')
            {
                if (bExpectingSimpleSelector && !bWhitespaceBeforeCombinator)
                {
                    Error = "CSS selector contains an unexpected combinator.";
                    return false;
                }
                if (bExplicitCombinatorPending)
                {
                    Error = "CSS selector contains consecutive combinators.";
                    return false;
                }
                bExpectingSimpleSelector = true;
                bWhitespaceBeforeCombinator = false;
                bExplicitCombinatorPending = true;
                continue;
            }

            if (bExplicitCombinatorPending)
                bExplicitCombinatorPending = false;
            bWhitespaceBeforeCombinator = false;

            if (std::isalnum(static_cast<unsigned char>(Character))
                || Character == '_' || Character == '-')
            {
                bExpectingSimpleSelector = false;
                continue;
            }

            if (Character == '#' || Character == '.' || Character == '*')
            {
                if (Character == '#' || Character == '.')
                {
                    if (Index + 1 >= Clean.size()
                        || !(std::isalnum(static_cast<unsigned char>(Clean[Index + 1]))
                            || Clean[Index + 1] == '_' || Clean[Index + 1] == '-'))
                    {
                        Error = "CSS id and class selectors require a name.";
                        return false;
                    }
                }
                bExpectingSimpleSelector = false;
                continue;
            }

            if (Character == ':')
            {
                const std::size_t Begin = Index + 1;
                std::size_t End = Begin;
                while (End < Clean.size()
                    && (std::isalnum(static_cast<unsigned char>(Clean[End]))
                        || Clean[End] == '-'))
                    ++End;
                const std::string Pseudo = Clean.substr(Begin, End - Begin);
                static const std::vector<std::string_view> Pseudos = {
                    "active", "checked", "disabled", "first-child",
                    "focus", "focus-visible", "hover", "last-child"
                };
                if (!Contains(Pseudos, Pseudo))
                {
                    Error = "CSS pseudo-class ':" + Pseudo
                        + "' is not supported by the Surface CSS profile.";
                    return false;
                }
                Index = End - 1;
                bExpectingSimpleSelector = false;
                continue;
            }

            Error = "CSS selector contains unsupported syntax.";
            return false;
        }

        if (bExpectingSimpleSelector || bExplicitCombinatorPending)
        {
            Error = "CSS selector cannot end with a combinator.";
            return false;
        }
        return true;
    }

    void EscapeMarkup(std::string_view Value, std::string& Out, bool bAttribute)
    {
        for (char Character : Value)
        {
            switch (Character)
            {
            case '&': Out += "&amp;"; break;
            case '<': Out += "&lt;"; break;
            case '>': Out += "&gt;"; break;
            case '"':
                if (bAttribute) Out += "&quot;";
                else Out.push_back(Character);
                break;
            default:
                Out.push_back(Character);
                break;
            }
        }
    }

    bool IsWhitespaceNode(const FMarkupNode& Node)
    {
        return Node.bText && Trim(Node.Value).empty();
    }

    bool ValidateBodyNode(
        const FMarkupNode& Node,
        TArray<FString>& OutStylesheets,
        std::string& Error,
        std::string& OutMarkup)
    {
        if (Node.bText)
        {
            EscapeMarkup(Node.Value, OutMarkup, false);
            return true;
        }

        if (!Contains(GetSupportedElements(), Node.Name))
        {
            Error = "Element '<" + Node.Name
                + ">' is not supported by the Surface XML profile.";
            return false;
        }

        const bool bVoidElement = Node.Name == "br" || Node.Name == "hr"
            || Node.Name == "img" || Node.Name == "input";
        if (bVoidElement)
        {
            for (const FMarkupNode& Child : Node.Children)
            {
                if (!IsWhitespaceNode(Child))
                {
                    Error = "Void element '<" + Node.Name + ">' cannot contain content.";
                    return false;
                }
            }
        }

        for (const auto& Attribute : Node.Attributes)
        {
            const std::string& Name = Attribute.first;
            if (Name == "tabindex"
                && Attribute.second != "0" && Attribute.second != "-1"
                && Attribute.second != "auto" && Attribute.second != "none")
            {
                Error = "The 'tabindex' attribute supports only 0/auto (sequential focus) and -1/none (programmatic focus only). Positive custom tab orders are not supported.";
                return false;
            }
            const bool bGlobal = Contains(GetGlobalAttributes(), Name);
            const bool bDataOrAria =
                Name.rfind("data-", 0) == 0 || Name.rfind("aria-", 0) == 0;
            bool bSpecific = false;

            if (Node.Name == "a")
                bSpecific = Name == "href" || Name == "target";
            else if (Node.Name == "button")
                bSpecific = Name == "type" || Name == "disabled"
                    || Name == "name" || Name == "value";
            else if (Node.Name == "img")
                bSpecific = Name == "src" || Name == "alt"
                    || Name == "width" || Name == "height";
            else if (Node.Name == "input")
                bSpecific = Name == "type" || Name == "name" || Name == "value"
                    || Name == "placeholder" || Name == "checked"
                    || Name == "disabled" || Name == "required"
                    || Name == "maxlength" || Name == "min" || Name == "max"
                    || Name == "step";
            else if (Node.Name == "label")
                bSpecific = Name == "for";
            else if (Node.Name == "textarea")
                bSpecific = Name == "name" || Name == "placeholder"
                    || Name == "disabled" || Name == "required"
                    || Name == "rows" || Name == "cols";
            else if (Node.Name == "select")
                bSpecific = Name == "name" || Name == "disabled" || Name == "required";
            else if (Node.Name == "option")
                bSpecific = Name == "value" || Name == "selected" || Name == "disabled";

            if (Name.rfind("on", 0) == 0)
            {
                Error = "Inline event attributes are not supported; use Surface event subscriptions.";
                return false;
            }
            if (!bGlobal && !bDataOrAria && !bSpecific)
            {
                Error = "Attribute '" + Name + "' is not supported on '<"
                    + Node.Name + ">'.";
                return false;
            }
            if (Name == "style")
            {
                std::string StyleError;
                if (!ValidateDeclarations(Attribute.second, StyleError))
                {
                    Error = "Inline style on '<" + Node.Name + ">': " + StyleError;
                    return false;
                }
            }
        }

        if (Node.Name == "img" && !FindAttribute(Node, "src"))
        {
            Error = "Image elements require a 'src' attribute.";
            return false;
        }

        OutMarkup += "<" + Node.Name;
        const std::string* ExistingStyle = FindAttribute(Node, "style");
        std::string TranslatedStyle = ExistingStyle ? *ExistingStyle : std::string();
        for (const auto& Attribute : Node.Attributes)
        {
            if (Attribute.first == "style")
                continue;
            if (Attribute.first == "tabindex")
            {
                if (!TranslatedStyle.empty() && TranslatedStyle.back() != ';')
                    TranslatedStyle += ';';
                TranslatedStyle += "tab-index:";
                TranslatedStyle += (Attribute.second == "0" || Attribute.second == "auto")
                    ? "auto;" : "none;";
                continue;
            }
            OutMarkup += " " + Attribute.first + "=\"";
            EscapeMarkup(Attribute.second, OutMarkup, true);
            OutMarkup += "\"";
        }
        if (!TranslatedStyle.empty())
        {
            OutMarkup += " style=\"";
            EscapeMarkup(TranslatedStyle, OutMarkup, true);
            OutMarkup += "\"";
        }
        if (bVoidElement)
        {
            OutMarkup += " />";
            return true;
        }

        OutMarkup += ">";
        for (const FMarkupNode& Child : Node.Children)
        {
            if (!ValidateBodyNode(Child, OutStylesheets, Error, OutMarkup))
                return false;
        }
        OutMarkup += "</" + Node.Name + ">";
        return true;
    }

    bool StripCssComments(std::string_view Source, std::string& Out, std::string& Error)
    {
        Out.clear();
        char Quote = 0;
        for (std::size_t Index = 0; Index < Source.size(); ++Index)
        {
            const char Character = Source[Index];
            if (Quote)
            {
                Out.push_back(Character);
                if (Character == '\\' && Index + 1 < Source.size())
                    Out.push_back(Source[++Index]);
                else if (Character == Quote)
                    Quote = 0;
                continue;
            }

            if (Character == '"' || Character == '\'')
            {
                Quote = Character;
                Out.push_back(Character);
                continue;
            }

            if (Character == '/' && Index + 1 < Source.size()
                && Source[Index + 1] == '*')
            {
                const std::size_t End = Source.find("*/", Index + 2);
                if (End == std::string_view::npos)
                {
                    Error = "CSS comment is not terminated.";
                    return false;
                }
                Out.append(End - Index + 2, ' ');
                Index = End + 1;
                continue;
            }

            Out.push_back(Character);
        }

        if (Quote)
        {
            Error = "CSS stylesheet contains an unterminated string.";
            return false;
        }
        return true;
    }

    bool ValidateStylesheet(std::string_view Source, std::string& Error)
    {
        std::string Clean;
        if (!StripCssComments(Source, Clean, Error))
            return false;

        std::size_t Position = 0;
        while (Position < Clean.size())
        {
            while (Position < Clean.size()
                && std::isspace(static_cast<unsigned char>(Clean[Position])))
                ++Position;
            if (Position == Clean.size())
                break;

            if (Clean[Position] == '@')
            {
                Error = "CSS at-rules are not supported by the Surface CSS profile.";
                return false;
            }

            const std::size_t OpenBrace = Clean.find('{', Position);
            if (OpenBrace == std::string::npos)
            {
                Error = "CSS rule is missing its opening '{'.";
                return false;
            }

            const std::string SelectorList = Trim(
                std::string_view(Clean).substr(Position, OpenBrace - Position));
            std::size_t SelectorBegin = 0;
            while (SelectorBegin <= SelectorList.size())
            {
                const std::size_t Comma = SelectorList.find(',', SelectorBegin);
                const std::size_t SelectorEnd = Comma == std::string::npos
                    ? SelectorList.size() : Comma;
                std::string SelectorError;
                if (!ValidateSelector(
                        std::string_view(SelectorList).substr(
                            SelectorBegin, SelectorEnd - SelectorBegin),
                        SelectorError))
                {
                    Error = SelectorError;
                    return false;
                }
                if (Comma == std::string::npos)
                    break;
                SelectorBegin = Comma + 1;
            }

            const std::size_t CloseBrace = Clean.find('}', OpenBrace + 1);
            if (CloseBrace == std::string::npos)
            {
                Error = "CSS rule is missing its closing '}'.";
                return false;
            }
            const std::size_t NestedBrace = Clean.find('{', OpenBrace + 1);
            if (NestedBrace != std::string::npos && NestedBrace < CloseBrace)
            {
                Error = "Nested CSS blocks are not supported.";
                return false;
            }

            std::string DeclarationError;
            if (!ValidateDeclarations(
                    std::string_view(Clean).substr(
                        OpenBrace + 1, CloseBrace - OpenBrace - 1),
                    DeclarationError))
            {
                Error = DeclarationError;
                return false;
            }
            Position = CloseBrace + 1;
        }
        return true;
    }

    bool ValidateBodyRoot(
        const FMarkupNode& Root,
        TArray<FString>& OutStylesheets,
        std::string& Error,
        std::string& OutMarkup)
    {
        const FMarkupNode* Head = nullptr;
        const FMarkupNode* Body = nullptr;
        for (const FMarkupNode& Child : Root.Children)
        {
            if (Child.bText)
            {
                if (!Trim(Child.Value).empty())
                {
                    Error = "Only <head> and <body> may be direct children of <surface>.";
                    return false;
                }
                continue;
            }

            if (Child.Name == "head")
            {
                if (Head)
                {
                    Error = "A Surface document can contain only one <head>.";
                    return false;
                }
                Head = &Child;
            }
            else if (Child.Name == "body")
            {
                if (Body)
                {
                    Error = "A Surface document must contain exactly one <body>.";
                    return false;
                }
                Body = &Child;
            }
            else
            {
                Error = "Element '<" + Child.Name
                    + ">' is not allowed directly inside <surface>.";
                return false;
            }
        }

        if (!Body)
        {
            Error = "A Surface document requires one <body> element.";
            return false;
        }
        if ((Head && !Head->Attributes.empty()) || !Body->Attributes.empty())
        {
            Error = "<head> and <body> do not accept attributes in the Surface XML profile.";
            return false;
        }

        OutMarkup = "<rml><head>";
        if (Head)
        {
            bool bHasTitle = false;
            for (const FMarkupNode& Child : Head->Children)
            {
                if (Child.bText)
                {
                    if (!Trim(Child.Value).empty())
                    {
                        Error = "Only <title> and <style> may appear inside <head>.";
                        return false;
                    }
                    continue;
                }

                if (Child.Name == "title")
                {
                    if (!Child.Attributes.empty())
                    {
                        Error = "<title> does not accept attributes in the Surface XML profile.";
                        return false;
                    }
                    if (bHasTitle)
                    {
                        Error = "A Surface document can contain only one <title>.";
                        return false;
                    }
                    bHasTitle = true;
                    OutMarkup += "<title>";
                    for (const FMarkupNode& TitleChild : Child.Children)
                    {
                        if (!TitleChild.bText)
                        {
                            Error = "<title> can contain text only.";
                            return false;
                        }
                        EscapeMarkup(TitleChild.Value, OutMarkup, false);
                    }
                    OutMarkup += "</title>";
                    continue;
                }

                if (Child.Name == "style")
                {
                    const std::string* Source = FindAttribute(Child, "src");
                    if (!Source || Source->empty() || !Child.Children.empty())
                    {
                        Error = "<style> requires a non-empty 'src' attribute and cannot contain content.";
                        return false;
                    }
                    for (const auto& Attribute : Child.Attributes)
                    {
                        if (Attribute.first != "src")
                        {
                            Error = "Only the 'src' attribute is supported on <style>.";
                            return false;
                        }
                    }
                    if (!EndsWithInsensitive(*Source, ".css"))
                    {
                        Error = "Surface stylesheets must use the '.css' extension.";
                        return false;
                    }

                    OutStylesheets.Add(FString(Source->c_str()));
                    OutMarkup += "<link type=\"text/rcss\" href=\"";
                    EscapeMarkup(*Source, OutMarkup, true);
                    OutMarkup += "\" />";
                    continue;
                }

                Error = "Element '<" + Child.Name
                    + ">' is not supported inside <head>.";
                return false;
            }
        }

        OutMarkup += "</head><body>";
        for (const FMarkupNode& Child : Body->Children)
        {
            if (!ValidateBodyNode(Child, OutStylesheets, Error, OutMarkup))
                return false;
        }
        OutMarkup += "</body></rml>";
        return true;
    }
}

namespace SurfaceMarkupFrontend
{
    bool IsXmlDocumentPath(const FString& Path)
    {
        return EndsWithInsensitive(Path.CStr(), ".xml");
    }

    bool IsCssStylesheetPath(const FString& Path)
    {
        return EndsWithInsensitive(Path.CStr(), ".css");
    }

    bool TranslateXmlDocument(
        const FString& Xml,
        FString& OutBackendMarkup,
        TArray<FString>& OutStylesheetPaths,
        FString& OutError)
    {
        OutBackendMarkup.Empty();
        OutStylesheetPaths.Empty();
        OutError.Empty();
        if (Xml.IsEmpty())
        {
            OutError = "Surface XML document is empty.";
            return false;
        }

        FMarkupNode Root;
        std::string Error;
        FXmlParser Parser(Xml);
        if (!Parser.Parse(Root, Error))
        {
            OutError = FString(Error.c_str());
            return false;
        }

        if (Root.Name != "surface")
        {
            OutError = "Surface XML documents must use a <surface> root element.";
            return false;
        }
        if (!Root.Attributes.empty())
        {
            OutError = "The <surface> root does not accept attributes.";
            return false;
        }

        std::string BackendMarkup;
        if (!ValidateBodyRoot(Root, OutStylesheetPaths, Error, BackendMarkup))
        {
            OutError = FString(Error.c_str());
            OutStylesheetPaths.Empty();
            return false;
        }

        OutBackendMarkup = FString(BackendMarkup.c_str());
        return true;
    }

    bool ValidateCssStylesheet(const FString& Css, FString& OutError)
    {
        OutError.Empty();
        std::string Error;
        if (!ValidateStylesheet(Css.CStr(), Error))
        {
            OutError = FString(Error.c_str());
            return false;
        }
        return true;
    }

    bool ValidateInlineStyle(const FString& Declarations, FString& OutError)
    {
        OutError.Empty();
        std::string Error;
        if (!ValidateDeclarations(Declarations.CStr(), Error))
        {
            OutError = FString(Error.c_str());
            return false;
        }
        return true;
    }

    bool ResolveStylesheetPath(
        const FString& DocumentPath,
        const FString& StylesheetReference,
        FString& OutResolvedPath)
    {
        OutResolvedPath.Empty();
        const std::string Reference(StylesheetReference.CStr());
        if (Reference.empty() || Reference.find(':') != std::string::npos)
            return false;

        std::string Combined;
        if (Reference.front() == '/')
            Combined = Reference;
        else if (Reference.rfind("Project/", 0) == 0)
            Combined = "/" + Reference;
        else
        {
            const std::string Document(DocumentPath.CStr());
            const std::size_t Slash = Document.find_last_of('/');
            if (Slash == std::string::npos)
                return false;
            Combined = Document.substr(0, Slash + 1) + Reference;
        }

        std::replace(Combined.begin(), Combined.end(), '\\', '/');
        std::vector<std::string> Segments;
        std::size_t Begin = 0;
        while (Begin <= Combined.size())
        {
            const std::size_t Slash = Combined.find('/', Begin);
            const std::size_t End = Slash == std::string::npos
                ? Combined.size() : Slash;
            const std::string Segment = Combined.substr(Begin, End - Begin);
            if (Segment == "..")
                return false;
            if (!Segment.empty() && Segment != ".")
                Segments.emplace_back(Segment);
            if (Slash == std::string::npos)
                break;
            Begin = Slash + 1;
        }

        if (Segments.empty())
            return false;
        std::string Resolved = "/";
        for (std::size_t Index = 0; Index < Segments.size(); ++Index)
        {
            if (Index)
                Resolved.push_back('/');
            Resolved += Segments[Index];
        }
        OutResolvedPath = FString(Resolved.c_str());
        return true;
    }
}
