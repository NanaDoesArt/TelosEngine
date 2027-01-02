#include "RmlUI/RmlUIRenderInterface.h"

#include "Content/SurfaceResourceProvider.h"
#include "Core.h"

#include <RmlUi/Core/RenderInterface.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>
#include <utility>

struct FRmlUIRenderInterface::FImpl : Rml::RenderInterface
{
    ISurfaceResourceProvider* ResourceProvider = nullptr;
    FSurfaceDrawList* CurrentDrawList = nullptr;

    std::unordered_map<Rml::CompiledGeometryHandle, FSurfaceGeometry> Geometries;
    std::unordered_map<Rml::TextureHandle, FSurfaceTextureResource> Textures;
    std::vector<uint64_t> ReleasedGeometryHandles;
    std::vector<uint64_t> ReleasedTextureHandles;

    uint64_t NextGeometryHandle = 1;
    uint64_t NextTextureHandle = 1;
    Rml::Matrix4f CurrentTransform = Rml::Matrix4f::Identity();
    bool bScissorEnabled = false;
    FIntRect ScissorRect;

    Rml::CompiledGeometryHandle CompileGeometry(
        Rml::Span<const Rml::Vertex> Vertices,
        Rml::Span<const int> Indices) override
    {
        if (Vertices.empty() || Indices.empty()
            || Vertices.size() > std::numeric_limits<uint32_t>::max()
            || Indices.size() > std::numeric_limits<uint32_t>::max())
        {
            return 0;
        }

        FSurfaceGeometry Geometry;
        Geometry.Handle = NextGeometryHandle++;
        if (Geometry.Handle == 0)
            return 0;

        for (const Rml::Vertex& Source : Vertices)
        {
            FSurfaceVertex& Destination = Geometry.Vertices.Emplace();
            Destination.Position[0] = Source.position.x;
            Destination.Position[1] = Source.position.y;
            Destination.Color[0] = Source.colour.red;
            Destination.Color[1] = Source.colour.green;
            Destination.Color[2] = Source.colour.blue;
            Destination.Color[3] = Source.colour.alpha;
            Destination.UV[0] = Source.tex_coord.x;
            Destination.UV[1] = Source.tex_coord.y;
        }

        for (int Index : Indices)
        {
            if (Index < 0 || static_cast<size_t>(Index) >= Vertices.size())
                return 0;
            Geometry.Indices.Add(static_cast<uint32_t>(Index));
        }

        const Rml::CompiledGeometryHandle Handle =
            static_cast<Rml::CompiledGeometryHandle>(Geometry.Handle);
        Geometries.emplace(Handle, std::move(Geometry));
        return Handle;
    }

    void RenderGeometry(
        Rml::CompiledGeometryHandle GeometryHandle,
        Rml::Vector2f Translation,
        Rml::TextureHandle TextureHandle) override
    {
        if (!CurrentDrawList)
            return;

        const auto GeometryIt = Geometries.find(GeometryHandle);
        if (GeometryIt == Geometries.end())
            return;

        const FSurfaceGeometry& Geometry = GeometryIt->second;
        if (!CurrentDrawList->HasGeometry(Geometry.Handle))
        {
            FSurfaceGeometry& Entry = CurrentDrawList->Geometries.Emplace();
            Entry.Handle = Geometry.Handle;
            Entry.Vertices = Geometry.Vertices;
            Entry.Indices = Geometry.Indices;
        }

        if (TextureHandle != 0)
        {
            const auto TextureIt = Textures.find(TextureHandle);
            if (TextureIt == Textures.end())
                return;

            const FSurfaceTextureResource& Texture = TextureIt->second;
            if (!CurrentDrawList->HasTexture(Texture.Handle))
            {
                FSurfaceTextureResource& Entry = CurrentDrawList->Textures.Emplace();
                Entry.Handle = Texture.Handle;
                Entry.Size = Texture.Size;
                Entry.Pixels = Texture.Pixels;
                Entry.Sampling = Texture.Sampling;
            }
        }

        FSurfaceDrawCommand& Command = CurrentDrawList->Commands.Emplace();
        Command.Geometry = Geometry.Handle;
        Command.Texture = TextureHandle == 0
            ? 0 : Textures.find(TextureHandle)->second.Handle;
        Command.Translation[0] = Translation.x;
        Command.Translation[1] = Translation.y;
        std::memcpy(Command.Transform, CurrentTransform.data(), sizeof(Command.Transform));
        Command.bScissorEnabled = bScissorEnabled;
        Command.ScissorRect = ScissorRect;
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle GeometryHandle) override
    {
        const auto It = Geometries.find(GeometryHandle);
        if (It == Geometries.end())
            return;
        ReleasedGeometryHandles.push_back(It->second.Handle);
        Geometries.erase(It);
    }

    Rml::TextureHandle LoadTexture(Rml::Vector2i& Dimensions, const Rml::String& Source) override
    {
        const FString SourcePath(Source.c_str());
        if (!ResourceProvider)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Cannot load image '{}': no Surface resource provider is installed.",
                SourcePath.CStr());
            return 0;
        }

        FSurfaceTextureData Loaded;
        if (!ResourceProvider->LoadTexture(SourcePath, Loaded))
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Resource provider failed to decode image '{}'.",
                SourcePath.CStr());
            return 0;
        }

        if (Loaded.Size.X <= 0 || Loaded.Size.Y <= 0
            || Loaded.Size.X > std::numeric_limits<uint16_t>::max()
            || Loaded.Size.Y > std::numeric_limits<uint16_t>::max())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Image '{}' has unsupported dimensions {}x{}.",
                SourcePath.CStr(), Loaded.Size.X, Loaded.Size.Y);
            return 0;
        }

        const uint64_t ExpectedSize =
            static_cast<uint64_t>(Loaded.Size.X) * static_cast<uint64_t>(Loaded.Size.Y) * 4u;
        if (ExpectedSize != static_cast<uint64_t>(Loaded.Pixels.Num())
            || ExpectedSize > SurfaceMaxTextureDataBytes
            || ExpectedSize > std::numeric_limits<uint32_t>::max())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Image '{}' returned {} pixel bytes for {}x{} RGBA8 data.",
                SourcePath.CStr(), Loaded.Pixels.Num(), Loaded.Size.X, Loaded.Size.Y);
            return 0;
        }

        FSurfaceTextureResource Texture;
        Texture.Handle = NextTextureHandle++;
        if (Texture.Handle == 0)
        {
            TELOS_LOG(LogCore, Error, "[SurfaceCore] Texture handle space was exhausted.");
            return 0;
        }
        Texture.Size = Loaded.Size;
        Texture.Pixels = std::move(Loaded.Pixels);
        Texture.Sampling = Loaded.Sampling;

        const Rml::TextureHandle Handle = static_cast<Rml::TextureHandle>(Texture.Handle);
        if (!Handle || !Textures.emplace(Handle, std::move(Texture)).second)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Could not register image resource '{}'.",
                SourcePath.CStr());
            return 0;
        }
        Dimensions = Rml::Vector2i(Loaded.Size.X, Loaded.Size.Y);
        return Handle;
    }

    Rml::TextureHandle GenerateTexture(
        Rml::Span<const Rml::byte> Source,
        Rml::Vector2i SourceDimensions) override
    {
        if (SourceDimensions.x <= 0 || SourceDimensions.y <= 0
            || SourceDimensions.x > std::numeric_limits<uint16_t>::max()
            || SourceDimensions.y > std::numeric_limits<uint16_t>::max())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Rejected generated texture with unsupported dimensions {}x{}.",
                SourceDimensions.x, SourceDimensions.y);
            return 0;
        }

        const uint64_t ExpectedSize =
            static_cast<uint64_t>(SourceDimensions.x)
            * static_cast<uint64_t>(SourceDimensions.y) * 4u;
        if (ExpectedSize != Source.size()
            || ExpectedSize > SurfaceMaxTextureDataBytes
            || ExpectedSize > std::numeric_limits<uint32_t>::max())
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Rejected generated texture with {} source bytes for {}x{} RGBA8 data.",
                Source.size(), SourceDimensions.x, SourceDimensions.y);
            return 0;
        }

        FSurfaceTextureResource Texture;
        Texture.Handle = NextTextureHandle++;
        if (Texture.Handle == 0)
            return 0;
        Texture.Size = FIntPoint(SourceDimensions.x, SourceDimensions.y);
        // RmlUi-generated glyph atlases contain antialiased coverage.
        Texture.Sampling = ESurfaceTextureSampling::Linear;
        for (size_t Index = 0; Index < Source.size(); ++Index)
            Texture.Pixels.Add(static_cast<uint8_t>(Source[Index]));

        const Rml::TextureHandle Handle = static_cast<Rml::TextureHandle>(Texture.Handle);
        if (!Handle || !Textures.emplace(Handle, std::move(Texture)).second)
        {
            TELOS_LOG(LogCore, Error,
                "[SurfaceCore] Could not register generated texture resource.");
            return 0;
        }
        return Handle;
    }

    void ReleaseTexture(Rml::TextureHandle TextureHandle) override
    {
        const auto It = Textures.find(TextureHandle);
        if (It == Textures.end())
            return;
        ReleasedTextureHandles.push_back(It->second.Handle);
        Textures.erase(It);
    }

    void EnableScissorRegion(bool Enable) override
    {
        bScissorEnabled = Enable;
    }

    void SetScissorRegion(Rml::Rectanglei Region) override
    {
        ScissorRect = FIntRect(
            Region.Left(), Region.Top(), Region.Right(), Region.Bottom());
    }

    void SetTransform(const Rml::Matrix4f* Transform) override
    {
        CurrentTransform = Transform ? *Transform : Rml::Matrix4f::Identity();
    }
};

FRmlUIRenderInterface::FRmlUIRenderInterface()
    : Impl(std::make_unique<FImpl>())
{
}

FRmlUIRenderInterface::~FRmlUIRenderInterface() = default;

void* FRmlUIRenderInterface::GetInterface() const
{
    return Impl.get();
}

void FRmlUIRenderInterface::SetResourceProvider(ISurfaceResourceProvider* Provider)
{
    if (Impl)
        Impl->ResourceProvider = Provider;
}

bool FRmlUIRenderInterface::BeginDrawList(FSurfaceDrawList& DrawList)
{
    if (!Impl || Impl->CurrentDrawList)
        return false;
    DrawList.Reset();
    Impl->CurrentDrawList = &DrawList;
    Impl->CurrentTransform = Rml::Matrix4f::Identity();
    Impl->bScissorEnabled = false;
    Impl->ScissorRect = FIntRect();
    return true;
}

void FRmlUIRenderInterface::EndDrawList()
{
    if (!Impl || !Impl->CurrentDrawList)
        return;

    FSurfaceDrawList* DrawList = Impl->CurrentDrawList;
    Impl->CurrentDrawList = nullptr;
    CollectReleasedResources(*DrawList);
}

void FRmlUIRenderInterface::CollectReleasedResources(FSurfaceDrawList& DrawList)
{
    if (!Impl || Impl->CurrentDrawList)
        return;

    for (uint64_t Handle : Impl->ReleasedGeometryHandles)
        DrawList.ReleasedGeometries.Add(Handle);
    for (uint64_t Handle : Impl->ReleasedTextureHandles)
        DrawList.ReleasedTextures.Add(Handle);

    Impl->ReleasedGeometryHandles.clear();
    Impl->ReleasedTextureHandles.clear();
}
