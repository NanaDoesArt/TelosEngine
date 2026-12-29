#pragma once

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/SystemInterface.h>

class IUIResourceProvider;

class FRmlUISystemInterface final : public Rml::SystemInterface
{
public:
    double GetElapsedTime() override;
    bool LogMessage(Rml::Log::Type Type, const Rml::String& Message) override;
};

class FRmlUIFileInterface final : public Rml::FileInterface
{
public:
    void SetResourceProvider(IUIResourceProvider* Provider);

    Rml::FileHandle Open(const Rml::String& Path) override;
    void Close(Rml::FileHandle File) override;
    size_t Read(void* Buffer, size_t Size, Rml::FileHandle File) override;
    bool Seek(Rml::FileHandle File, long Offset, int Origin) override;
    size_t Tell(Rml::FileHandle File) override;

private:
    IUIResourceProvider* ResourceProvider = nullptr;
};
