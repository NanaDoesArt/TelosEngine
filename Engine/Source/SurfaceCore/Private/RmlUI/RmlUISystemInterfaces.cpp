#include "RmlUI/RmlUISystemInterfaces.h"

#include "Core.h"
#include "Containers/String.h"
#include "Content/SurfaceResourceProvider.h"
#include "Content/SurfacePlatformServices.h"
#include "Misc/FileSystem.h"
#include "Markup/SurfaceMarkupFrontend.h"
#include "HAL/PlatformTime.h"

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/SystemInterface.h>
#include <RmlUi/Core/TextInputContext.h>
#include <RmlUi/Core/TextInputHandler.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

namespace
{
    ESurfaceCursor ToSurfaceCursor(const Rml::String& CursorName)
    {
        // RmlUi also emits these names while its middle-button autoscroll mode
        // is active. Surface has one all-direction movement cursor for them.
        if (CursorName.rfind("rmlui-scroll-", 0) == 0)
            return ESurfaceCursor::Move;

        if (CursorName == "text" || CursorName == "vertical-text")
            return ESurfaceCursor::Text;
        if (CursorName == "pointer" || CursorName == "copy"
            || CursorName == "alias" || CursorName == "grab"
            || CursorName == "grabbing")
            return ESurfaceCursor::Pointer;
        if (CursorName == "cross" || CursorName == "crosshair"
            || CursorName == "cell")
            return ESurfaceCursor::Crosshair;
        if (CursorName == "move")
            return ESurfaceCursor::Move;
        if (CursorName == "resize" || CursorName == "all-scroll")
            return ESurfaceCursor::ResizeAll;
        if (CursorName == "ew-resize" || CursorName == "col-resize"
            || CursorName == "e-resize" || CursorName == "w-resize")
            return ESurfaceCursor::ResizeHorizontal;
        if (CursorName == "ns-resize" || CursorName == "row-resize"
            || CursorName == "n-resize" || CursorName == "s-resize")
            return ESurfaceCursor::ResizeVertical;
        if (CursorName == "nesw-resize" || CursorName == "ne-resize"
            || CursorName == "sw-resize")
            return ESurfaceCursor::ResizeDiagonalNESW;
        if (CursorName == "nwse-resize" || CursorName == "nw-resize"
            || CursorName == "se-resize")
            return ESurfaceCursor::ResizeDiagonalNWSE;
        if (CursorName == "wait" || CursorName == "progress")
            return ESurfaceCursor::Wait;
        if (CursorName == "not-allowed" || CursorName == "unavailable"
            || CursorName == "no-drop")
            return ESurfaceCursor::NotAllowed;
        return ESurfaceCursor::Default;
    }

    struct FRmlUIFile
    {
        TArray<uint8_t> Contents;
        size_t Position = 0;
    };

    FRmlUIFile* ToFile(Rml::FileHandle Handle)
    {
        return reinterpret_cast<FRmlUIFile*>(Handle);
    }
}

struct FRmlUISystemInterface::FImpl : Rml::SystemInterface
{
    FImpl()
        : StartTime(FPlatformTime::Seconds())
    {
    }

    double GetElapsedTime() override
    {
        return FPlatformTime::Seconds() - StartTime;
    }

    void SetMouseCursor(const Rml::String& CursorName) override
    {
        if (PlatformServices)
            PlatformServices->SetCursor(ToSurfaceCursor(CursorName));
    }

    void SetClipboardText(const Rml::String& Text) override
    {
        if (PlatformServices)
            PlatformServices->SetClipboardText(FString(Text.c_str()));
    }

    void GetClipboardText(Rml::String& Text) override
    {
        Text.clear();
        if (PlatformServices)
        {
            const FString ClipboardText = PlatformServices->GetClipboardText();
            Text.assign(ClipboardText.CStr());
        }
    }

    void ActivateKeyboard(Rml::Vector2f CaretPosition, float LineHeight) override
    {
        if (PlatformServices)
            PlatformServices->ActivateTextInput(CaretPosition.x, CaretPosition.y, LineHeight);
    }

    void DeactivateKeyboard() override
    {
        if (PlatformServices)
            PlatformServices->DeactivateTextInput();
    }

    void SetPlatformServices(ISurfacePlatformServices* Services)
    {
        PlatformServices = Services;
    }

    ISurfacePlatformServices* PlatformServices = nullptr;
    double StartTime = 0.0;

    bool LogMessage(Rml::Log::Type Type, const Rml::String& Message) override
    {
        switch (Type)
        {
        case Rml::Log::LT_ERROR:
        case Rml::Log::LT_ASSERT:
            TELOS_LOG(LogCore, Error, "[RmlUi] {}", Message.c_str());
            break;
        case Rml::Log::LT_WARNING:
            TELOS_LOG(LogCore, Warning, "[RmlUi] {}", Message.c_str());
            break;
        case Rml::Log::LT_DEBUG:
            TELOS_LOG(LogCore, Trace, "[RmlUi] {}", Message.c_str());
            break;
        case Rml::Log::LT_ALWAYS:
        case Rml::Log::LT_INFO:
        default:
            TELOS_LOG(LogCore, Info, "[RmlUi] {}", Message.c_str());
            break;
        }
        return true;
    }
};

struct FRmlUITextInputHandler::FImpl : Rml::TextInputHandler
{
    void OnActivate(Rml::TextInputContext* InputContext) override
    {
        ActiveContext = InputContext;
        ResetComposition();
    }

    void OnDeactivate(Rml::TextInputContext* InputContext) override
    {
        if (ActiveContext != InputContext)
            return;

        ClearComposition(true);
        ActiveContext = nullptr;
    }

    void OnDestroy(Rml::TextInputContext* InputContext) override
    {
        if (ActiveContext == InputContext)
        {
            ActiveContext = nullptr;
            ResetComposition();
        }
    }

    bool ProcessTextEditing(const FString& InText, int32_t SelectionStart, int32_t SelectionLength)
    {
        if (!ActiveContext)
            return false;

        const Rml::String Text(InText.CStr());
        if (Text.empty())
        {
            ClearComposition(true);
            return true;
        }

        if (!bHasComposition)
        {
            ActiveContext->GetSelectionRange(CompositionStart, CompositionEnd);
            bHasComposition = true;
        }

        // Replace the previous preedit range, then mark the new range for visual
        // composition feedback. RmlUi text positions count UTF-8 code points.
        ActiveContext->SetText(Text, CompositionStart, CompositionEnd);
        const int32_t CompositionLength = static_cast<int32_t>(
            Rml::StringUtilities::LengthUTF8(Text));
        CompositionEnd = CompositionStart + CompositionLength;
        ActiveContext->SetCompositionRange(CompositionStart, CompositionEnd);

        // SDL reports the caret and selected range inside the preedit string.
        // Clamp defensively because IME implementations can omit these values.
        if (SelectionStart >= 0)
        {
            const int32_t Start = std::min(SelectionStart, CompositionLength);
            const int32_t Length = std::max(0, SelectionLength);
            const int32_t End = std::min(Start + Length, CompositionLength);
            ActiveContext->SetSelectionRange(
                CompositionStart + Start,
                CompositionStart + End);
        }
        else
        {
            ActiveContext->SetCursorPosition(CompositionEnd);
        }

        return true;
    }

    bool CommitText(const FString& InText)
    {
        if (!ActiveContext || !bHasComposition)
            return false;

        const Rml::String Text(InText.CStr());
        const int32_t CommitStart = CompositionStart;
        ActiveContext->SetCompositionRange(CompositionStart, CompositionEnd);
        ActiveContext->CommitComposition(Text);
        ActiveContext->SetCursorPosition(
            CommitStart + static_cast<int32_t>(Rml::StringUtilities::LengthUTF8(Text)));
        ActiveContext->SetCompositionRange(0, 0);
        ResetComposition();
        return true;
    }

    void ClearComposition(bool bRemovePreedit)
    {
        if (ActiveContext && bHasComposition)
        {
            if (bRemovePreedit)
                ActiveContext->SetText(Rml::String(), CompositionStart, CompositionEnd);
            ActiveContext->SetCompositionRange(0, 0);
        }
        ResetComposition();
    }

    void ResetComposition()
    {
        CompositionStart = 0;
        CompositionEnd = 0;
        bHasComposition = false;
    }

    Rml::TextInputContext* ActiveContext = nullptr;
    int32_t CompositionStart = 0;
    int32_t CompositionEnd = 0;
    bool bHasComposition = false;
};

struct FRmlUIFileInterface::FImpl : Rml::FileInterface
{
    ISurfaceResourceProvider* ResourceProvider = nullptr;

    Rml::FileHandle Open(const Rml::String& Path) override
    {
        constexpr uint64_t MaxSurfaceResourceBytes = 64ull * 1024ull * 1024ull;
        std::unique_ptr<FRmlUIFile> File = std::make_unique<FRmlUIFile>();
        const FString FilePath(Path.c_str());

        if (ResourceProvider)
        {
            // An installed provider owns the namespace and its validation policy.
            // Never retry a rejected package path against the host filesystem.
            if (!ResourceProvider->LoadFile(FilePath, File->Contents))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SurfaceCore] Resource provider rejected or could not read '{}'.",
                    FilePath.CStr());
                return Rml::FileHandle{};
            }
        }
        else
        {
            uint64_t FileSize = 0;
            if (!FFileSystem::GetFileSize(FilePath, FileSize))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SurfaceCore] Could not resolve resource '{}'.",
                    FilePath.CStr());
                return Rml::FileHandle{};
            }
            if (FileSize > MaxSurfaceResourceBytes)
            {
                TELOS_LOG(LogCore, Error,
                    "[SurfaceCore] Resource '{}' exceeds the 64 MiB Surface resource limit.",
                    FilePath.CStr());
                return Rml::FileHandle{};
            }
            if (!FFileSystem::ReadFile(FilePath, File->Contents, MaxSurfaceResourceBytes))
            {
                TELOS_LOG(LogCore, Warning,
                    "[SurfaceCore] Could not read resource '{}'.",
                    FilePath.CStr());
                return Rml::FileHandle{};
            }
        }

        if (File->Contents.IsEmpty())
        {
            TELOS_LOG(LogCore, Warning,
                "[SurfaceCore] Resource '{}' is empty.",
                FilePath.CStr());
            return Rml::FileHandle{};
        }
        if (static_cast<uint64_t>(File->Contents.Num()) > MaxSurfaceResourceBytes)
        {
            File->Contents.Empty();
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Resource '{}' exceeds the 64 MiB Surface resource limit.",
                FilePath.CStr());
            return Rml::FileHandle{};
        }

        if (SurfaceMarkupFrontend::IsCssStylesheetPath(FilePath))
        {
            const std::string CssSource(
                reinterpret_cast<const char*>(File->Contents.GetData()),
                static_cast<std::size_t>(File->Contents.Num()));
            const bool bHasNullByte = CssSource.find('\0') != std::string::npos;
            FString Error;
            if (bHasNullByte
                || !SurfaceMarkupFrontend::ValidateCssStylesheet(
                    FString(CssSource.c_str()), Error))
            {
                TELOS_LOG(LogCore, Error,
                    "[SurfaceCore] Rejected CSS resource '{}': {}",
                    FilePath.CStr(),
                    bHasNullByte ? "stylesheet contains a null byte." : Error.CStr());
                return Rml::FileHandle{};
            }
        }

        return reinterpret_cast<Rml::FileHandle>(File.release());
    }

    void Close(Rml::FileHandle Handle) override
    {
        delete ToFile(Handle);
    }

    size_t Read(void* Buffer, size_t Size, Rml::FileHandle Handle) override
    {
        FRmlUIFile* File = ToFile(Handle);
        if (!File || !Buffer || Size == 0)
            return 0;

        const size_t Length = static_cast<size_t>(File->Contents.Num());
        if (File->Position >= Length)
            return 0;

        const size_t Count = std::min(Size, Length - File->Position);
        std::memcpy(Buffer, File->Contents.GetData() + File->Position, Count);
        File->Position += Count;
        return Count;
    }

    bool Seek(Rml::FileHandle Handle, long Offset, int Origin) override
    {
        FRmlUIFile* File = ToFile(Handle);
        if (!File)
            return false;

        int64_t Base = 0;
        switch (Origin)
        {
        case SEEK_SET: Base = 0; break;
        case SEEK_CUR: Base = static_cast<int64_t>(File->Position); break;
        case SEEK_END: Base = static_cast<int64_t>(File->Contents.Num()); break;
        default: return false;
        }

        const int64_t NewPosition = Base + static_cast<int64_t>(Offset);
        if (NewPosition < 0
            || NewPosition > static_cast<int64_t>(File->Contents.Num()))
        {
            return false;
        }

        File->Position = static_cast<size_t>(NewPosition);
        return true;
    }

    size_t Tell(Rml::FileHandle Handle) override
    {
        FRmlUIFile* File = ToFile(Handle);
        return File ? File->Position : 0;
    }
};

FRmlUISystemInterface::FRmlUISystemInterface()
    : Impl(std::make_unique<FImpl>())
{
}

FRmlUISystemInterface::~FRmlUISystemInterface() = default;

void* FRmlUISystemInterface::GetInterface() const
{
    return Impl.get();
}

void FRmlUISystemInterface::SetPlatformServices(ISurfacePlatformServices* Services)
{
    if (Impl)
        Impl->SetPlatformServices(Services);
}

FRmlUIFileInterface::FRmlUIFileInterface()
    : Impl(std::make_unique<FImpl>())
{
}

FRmlUIFileInterface::~FRmlUIFileInterface() = default;

void* FRmlUIFileInterface::GetInterface() const
{
    return Impl.get();
}

void FRmlUIFileInterface::SetResourceProvider(ISurfaceResourceProvider* Provider)
{
    if (Impl)
        Impl->ResourceProvider = Provider;
}

FRmlUITextInputHandler::FRmlUITextInputHandler()
    : Impl(std::make_unique<FImpl>())
{
}

FRmlUITextInputHandler::~FRmlUITextInputHandler() = default;

void* FRmlUITextInputHandler::GetHandler() const
{
    return Impl.get();
}

bool FRmlUITextInputHandler::ProcessTextEditing(
    const FString& Text,
    int32_t SelectionStart,
    int32_t SelectionLength)
{
    return Impl && Impl->ProcessTextEditing(Text, SelectionStart, SelectionLength);
}

bool FRmlUITextInputHandler::CommitText(const FString& Text)
{
    return Impl && Impl->CommitText(Text);
}

void FRmlUITextInputHandler::CancelComposition()
{
    if (Impl)
        Impl->ClearComposition(true);
}
