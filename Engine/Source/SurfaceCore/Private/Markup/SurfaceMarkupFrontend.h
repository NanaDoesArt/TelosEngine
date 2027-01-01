#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"

namespace SurfaceMarkupFrontend
{
    // Surface XML documents use a <surface> root with optional <head> and one
    // required <body>. The frontend emits the private backend's native document
    // representation; backend-specific syntax never reaches module consumers.
    bool IsXmlDocumentPath(const FString& Path);
    bool IsCssStylesheetPath(const FString& Path);

    bool TranslateXmlDocument(
        const FString& Xml,
        FString& OutBackendMarkup,
        TArray<FString>& OutStylesheetPaths,
        FString& OutError);

    bool ValidateCssStylesheet(const FString& Css, FString& OutError);
    bool ValidateInlineStyle(const FString& Declarations, FString& OutError);

    bool ResolveStylesheetPath(
        const FString& DocumentPath,
        const FString& StylesheetReference,
        FString& OutResolvedPath);
}
