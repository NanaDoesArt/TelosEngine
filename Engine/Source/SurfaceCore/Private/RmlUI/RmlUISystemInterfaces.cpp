#include "RmlUI/RmlUISystemInterfaces.h"

#include "Core.h"
#include "Content/SurfaceResourceProvider.h"
#include "Misc/FileSystem.h"
#include "HAL/PlatformTime.h"

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/SystemInterface.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

namespace
{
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

struct FRmlUIFileInterface::FImpl : Rml::FileInterface
{
    ISurfaceResourceProvider* ResourceProvider = nullptr;

    Rml::FileHandle Open(const Rml::String& Path) override
    {
        std::unique_ptr<FRmlUIFile> File = std::make_unique<FRmlUIFile>();
        const FString FilePath(Path.c_str());

        if (!ResourceProvider
            || !ResourceProvider->LoadFile(FilePath, File->Contents))
        {
            uint64_t FileSize = 0;
            if (!FFileSystem::GetFileSize(FilePath, FileSize)
                || !FFileSystem::ReadFile(FilePath, File->Contents, FileSize))
            {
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
