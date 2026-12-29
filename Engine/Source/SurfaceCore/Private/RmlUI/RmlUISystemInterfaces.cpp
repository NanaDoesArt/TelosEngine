#include "RmlUI/RmlUISystemInterfaces.h"

#include "Core.h"
#include "Content/SurfaceResourceProvider.h"

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/SystemInterface.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>

namespace
{
    const std::chrono::steady_clock::time_point GStartTime = std::chrono::steady_clock::now();

    struct FRmlUIFile
    {
        FILE* Stream = nullptr;
        TArray<uint8_t> Memory;
        size_t Position = 0;

        ~FRmlUIFile()
        {
            if (Stream)
                std::fclose(Stream);
        }
    };

    FRmlUIFile* ToFile(Rml::FileHandle Handle)
    {
        return reinterpret_cast<FRmlUIFile*>(Handle);
    }
}

struct FRmlUISystemInterface::FImpl final : Rml::SystemInterface
{
    double GetElapsedTime() override
    {
        const auto Elapsed = std::chrono::steady_clock::now() - GStartTime;
        return std::chrono::duration<double>(Elapsed).count();
    }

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
            TELOS_LOG(LogCore, Debug, "[RmlUi] {}", Message.c_str());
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

struct FRmlUIFileInterface::FImpl final : Rml::FileInterface
{
    ISurfaceResourceProvider* ResourceProvider = nullptr;

    Rml::FileHandle Open(const Rml::String& Path) override
    {
        std::unique_ptr<FRmlUIFile> File = std::make_unique<FRmlUIFile>();
        if (ResourceProvider
            && ResourceProvider->LoadFile(FString(Path.c_str()), File->Memory))
        {
            return reinterpret_cast<Rml::FileHandle>(File.release());
        }

#if defined(_WIN32)
        if (fopen_s(&File->Stream, Path.c_str(), "rb") != 0)
            return nullptr;
#else
        File->Stream = std::fopen(Path.c_str(), "rb");
        if (!File->Stream)
            return nullptr;
#endif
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

        if (File->Stream)
            return std::fread(Buffer, 1, Size, File->Stream);

        const size_t Length = static_cast<size_t>(File->Memory.Num());
        if (File->Position >= Length)
            return 0;

        const size_t Count = std::min(Size, Length - File->Position);
        std::memcpy(Buffer, File->Memory.GetData() + File->Position, Count);
        File->Position += Count;
        return Count;
    }

    bool Seek(Rml::FileHandle Handle, long Offset, int Origin) override
    {
        FRmlUIFile* File = ToFile(Handle);
        if (!File)
            return false;

        if (File->Stream)
            return std::fseek(File->Stream, Offset, Origin) == 0;

        int64_t Base = 0;
        switch (Origin)
        {
        case SEEK_SET: Base = 0; break;
        case SEEK_CUR: Base = static_cast<int64_t>(File->Position); break;
        case SEEK_END: Base = static_cast<int64_t>(File->Memory.Num()); break;
        default: return false;
        }

        const int64_t NewPosition = Base + static_cast<int64_t>(Offset);
        if (NewPosition < 0 || NewPosition > static_cast<int64_t>(File->Memory.Num()))
            return false;

        File->Position = static_cast<size_t>(NewPosition);
        return true;
    }

    size_t Tell(Rml::FileHandle Handle) override
    {
        FRmlUIFile* File = ToFile(Handle);
        if (!File)
            return 0;
        if (!File->Stream)
            return File->Position;
        const long Position = std::ftell(File->Stream);
        return Position < 0 ? 0 : static_cast<size_t>(Position);
    }
};

FRmlUISystemInterface::FRmlUISystemInterface()
    : Impl(std::make_unique<FImpl>())
{
}
FRmlUISystemInterface::~FRmlUISystemInterface() = default;
void* FRmlUISystemInterface::GetInterface() const { return Impl.get(); }

FRmlUIFileInterface::FRmlUIFileInterface()
    : Impl(std::make_unique<FImpl>())
{
}
FRmlUIFileInterface::~FRmlUIFileInterface() = default;
void* FRmlUIFileInterface::GetInterface() const { return Impl.get(); }
void FRmlUIFileInterface::SetResourceProvider(ISurfaceResourceProvider* Provider)
{
    if (Impl)
        Impl->ResourceProvider = Provider;
}
