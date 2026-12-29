#pragma once
#include "EngineAPI.h"
#include "Object/Object.h"
#include "Assets/Asset.h"
#include "Templates/SharedObjectPtr.h"
#include "Archive.h"
#include "Delegates/Delegate.h"
#include "Engine/FrameTime.h"
#include "Engine/FrameMetrics.h"
#include "Engine/RenderThread.h"
#include "Engine/PrimitiveMeshLibrary.h"

#include <type_traits>
#include "RenderCore/RenderDevice.h"
#include "Subsystems/Subsystem.h"
#include "Containers/Array.h"
#include "Engine.generated.h"


struct FApplicationEvent;
class RWorld;
class RGameInstance;
class IShaderProgramFactory;
class FRendererSceneManager;
class FSceneViewportManager;
class FEngineSurfaceResourceProvider;
class RTexture2D;
class RStaticMesh;
struct FPrimitiveComponentRenderData;
struct FLightComponentRenderData;
struct FRenderFrameState;
struct FEngineFrameTimingSample;

enum class EWorldContextType : uint8_t
{
    Game,
    Editor,
    PlayInEditor,
    Preview
};

struct FWorldContext
{
    RWorld* World = nullptr;
    RGameInstance* GameInstance = nullptr;
    EWorldContextType Type = EWorldContextType::Game;
    FString PackagePath;
};

RCLASS()
class Engine_API REngine : public RObject
{
    GENERATED()
public:
    REngine();
    virtual ~REngine();
    //RObject Interface begin.
    virtual void Serialize(FArchive& Ar) override;
    //RObject Interface end.

    virtual void Init();
    virtual void Start();
    virtual void Shutdown();
    virtual void Tick(const FFrameTime& FrameTime);

    // Game-Thread stage: capture immutable frame data from Worlds and components.
    virtual void PrepareRender(double TimeSeconds);
    // Called on the Game Thread to create an immutable command for the Render Thread.
    // The default implementation captures the prepared scene viewports for the
    // Renderer-owned scenes so Render Thread rendering never reads World state.
    virtual FRenderThread::FCommand CreateRenderCommand();

    // Selected by the concrete engine configuration and consumed by RenderCore at startup.
    virtual ERenderGraphicsAPI GetGraphicsAPI() const { return ERenderGraphicsAPI::Default; }
    virtual bool GetVSync() const { return false; }
    virtual bool GetEnableRHIValidation() const { return false; }
    virtual bool GetEnableRenderStats() const { return false; }

    RWorld* GetWorld() const;
    bool GetLatestFrameMetrics(FEngineFrameMetrics& OutMetrics) const;
    FRenderDevice* GetRenderDevice() const { return RenderDevice.Get(); }
    bool InitializeTextureAssetResource(RTexture2D& Texture);
    bool InitializeStaticMeshAssetResource(RStaticMesh& Mesh);
    FPrimitiveMeshLibrary& GetPrimitiveMeshes();
    IShaderProgramFactory* GetShaderProgramFactory() const { return ShaderProgramFactory; }
    RGameInstance* GetGameInstance() const { return GameInstance; }

    RWorld* CreateWorld(EWorldContextType Type, RGameInstance* InGameInstance = nullptr);
    RWorld* DuplicateWorld(
        RWorld* SourceWorld,
        EWorldContextType Type,
        RGameInstance* InGameInstance = nullptr,
        FString* OutError = nullptr);
    RWorld* LoadWorldPackage(
        const FString& PackagePath,
        EWorldContextType Type,
        RGameInstance* InGameInstance = nullptr,
        FString* OutError = nullptr);
    bool SaveWorldPackage(RWorld* World, FString* OutError = nullptr);
    bool SaveWorldPackage(
        RWorld* World,
        const FString& PackagePath,
        FString* OutError = nullptr);
    bool DestroyWorld(RWorld* InWorld);
    bool SetActiveWorld(RWorld* InWorld);
    const TArray<FWorldContext>& GetWorldContexts() const { return WorldContexts; }

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }

    // Receives platform-agnostic input/window events after the platform queue is pumped.
    // Override in a project engine to route them to input, UI, and gameplay systems.
    virtual void OnApplicationEvent(const FApplicationEvent& Event);

protected:
    // Execute backend work on the Render Thread. RHI backends with a dedicated
    // submission thread may then marshal the operation to that owner internally.
    bool ExecuteRenderThreadCommand(FRenderThread::FCommand Command);

    template <typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, FRenderThread::FCommand>)
    bool ExecuteRenderThreadCommand(Functor&& InCommand)
    {
        FRenderThread::FCommand Command;
        Command.BindLambda(eastl::forward<Functor>(InCommand));
        return ExecuteRenderThreadCommand(eastl::move(Command));
    }

    FRendererSceneManager* GetRendererSceneManager() const { return RendererScenes.Get(); }
    FSceneViewportManager* GetSceneViewportManager() const { return SceneViewportManager.Get(); }

public:
    DECLARE_EVENT_OneParam(REngine, FOnExitRequested, int32);
    DECLARE_EVENT_TwoParams(REngine, FOnWorldLoaded, RWorld*, EWorldContextType);
    DECLARE_EVENT_TwoParams(REngine, FOnWorldUnloaded, RWorld*, EWorldContextType);
    DECLARE_EVENT_TwoParams(REngine, FOnActiveWorldChanged, RWorld*, RWorld*);

    FOnExitRequested OnExitRequested;
    FOnWorldLoaded OnWorldLoaded;
    FOnWorldUnloaded OnWorldUnloaded;
    FOnActiveWorldChanged OnActiveWorldChanged;

    // A non-zero status marks the process run as failed while still allowing normal shutdown.
    void RequestExit(int32 ExitCode = 0) { OnExitRequested.Broadcast(ExitCode); }

private:
    friend class RWorld;
    friend class FWorldPackageManager;
    bool RegisterWorldContext(
        RWorld* World,
        EWorldContextType Type,
        RGameInstance* InGameInstance,
        const FString& PackagePath,
        bool bRebuildRuntimeState);

    bool CreateRendererScene(uint64_t SceneId);
    void DestroyRendererScene(uint64_t SceneId);
    void RegisterWorldPrimitive(
        uint64_t SceneId,
        uint64_t ComponentId,
        const FPrimitiveComponentRenderData& Data);
    void UpdateWorldPrimitive(
        uint64_t SceneId,
        uint64_t ComponentId,
        const FPrimitiveComponentRenderData& Data);
    void UpdateWorldPrimitiveTransform(
        uint64_t SceneId,
        uint64_t ComponentId,
        const FPrimitiveComponentRenderData& Data);
    void UnregisterWorldPrimitive(uint64_t SceneId, uint64_t ComponentId);
    void RegisterWorldLight(uint64_t SceneId, uint64_t ComponentId, const FLightComponentRenderData& Data);
    void UpdateWorldLight(uint64_t SceneId, uint64_t ComponentId, const FLightComponentRenderData& Data);
    void UnregisterWorldLight(uint64_t SceneId, uint64_t ComponentId);
    bool WaitForRenderFrameSlot();
    bool FlushPendingSceneUpdates();
    void CompleteRenderFrame(const FEngineFrameTimingSample& Metrics);
    void ReleaseTextureAssetResources();
    void ReleaseStaticMeshAssetResources();

    RGameInstance* GameInstance = nullptr; // Session lifetime is independent of world lifetime.
    TArray<FWorldContext> WorldContexts;
    int32_t ActiveWorldContextIndex = -1;
    FSubsystemCollection<REngineSubsystem> Subsystems;
    TUniquePtr<FRenderDevice> RenderDevice;
    TUniquePtr<FRenderThread> RenderThread;
    TUniquePtr<FRendererSceneManager> RendererScenes;
    TSharedPtr<FSceneViewportManager> SceneViewportManager;
    IShaderProgramFactory* ShaderProgramFactory = nullptr;
    TUniquePtr<FRenderFrameState> RenderFrameState;
    TArray<TSharedObjectPtr<RAsset>> InitializedTextureAssets;
    TArray<TSharedObjectPtr<RAsset>> InitializedStaticMeshAssets;
    TUniquePtr<FPrimitiveMeshLibrary> PrimitiveMeshes;
    TUniquePtr<FEngineSurfaceResourceProvider> SurfaceResourceProvider;
    bool bOwnsProjectContentPackageMount = false;
    bool bHasStarted = false;
};
extern Engine_API class REngine* GEngine;
