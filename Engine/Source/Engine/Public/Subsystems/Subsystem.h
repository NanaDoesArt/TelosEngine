#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "Containers/Array.h"
#include "Logging/Log.h"
#include <type_traits>

#include "Subsystem.generated.h"

class RWorld;
class RGameInstance;
class REngine;
class RPlayer;
class WPlayerController;
class WPlayerUnit;
class WGameRule;

RCLASS(Abstract)
class Engine_API RSubsystem : public RObject
{
    GENERATED()
public:
    virtual void Initialize() {}
    virtual void Deinitialize() {}
    virtual void Tick(float DeltaSeconds) {}
};

RCLASS(Abstract)
class Engine_API RWorldSubsystem : public RSubsystem
{
    GENERATED()
public:
    RWorld* GetWorld() const;
};

RCLASS(Abstract)
class Engine_API RGameInstanceSubsystem : public RSubsystem
{
    GENERATED()
public:
    RGameInstance* GetGameInstance() const;
};

RCLASS(Abstract)
class Engine_API RPlayerSubsystem : public RSubsystem
{
    GENERATED()
public:
    RPlayer* GetPlayer() const;
};

RCLASS(Abstract)
class Engine_API REngineSubsystem : public RSubsystem
{
    GENERATED()
public:
    REngine* GetEngine() const;
};

RCLASS(Abstract)
class Engine_API REditorSubsystem : public RSubsystem
{
    GENERATED()
};

template <typename TSubsystemBase>
class FSubsystemCollection
{
    static_assert(std::is_base_of_v<RSubsystem, TSubsystemBase>,
        "Subsystem collections require an RSubsystem-derived base.");

public:
    explicit FSubsystemCollection(RObject* InOwner = nullptr) : Owner(InOwner) {}
    FSubsystemCollection(const FSubsystemCollection&) = delete;
    FSubsystemCollection& operator=(const FSubsystemCollection&) = delete;

    bool Initialize()
    {
        if (bInitialized || !Owner)
            return false;

        const FClassInfo* BaseClass =
            FObjectRegistry::Get().FindClass(TSubsystemBase::StaticClassName());
        if (!BaseClass)
        {
            TELOS_LOG(LogCore, Error, "[Subsystem] Base class '{}' is not registered.",
                TSubsystemBase::StaticClassName());
            return false;
        }

        const TArray<const FClassInfo*> Classes =
            FObjectRegistry::Get().GetDerivedClasses(BaseClass);
        for (const FClassInfo* Class : Classes)
        {
            if (!Class || Class == BaseClass ||
                Class->GetTypeInfo()->Metadata.Has("Abstract"))
                continue;

            TSubsystemBase* Instance = NewObject<TSubsystemBase>(Owner, Class);
            if (!Instance)
            {
                TELOS_LOG(LogCore, Error, "[Subsystem] Failed to construct '{}'.",
                    Class->GetName().CStr());
                Deinitialize();
                return false;
            }

            Instances.Add(Instance);
            Instance->Initialize();
        }

        bInitialized = true;
        return true;
    }

    void Deinitialize()
    {
        for (int32_t Index = Instances.Num() - 1; Index >= 0; --Index)
        {
            TSubsystemBase* Instance = Instances[Index];
            if (Instance)
            {
                Instance->Deinitialize();
                Destroy(Instance);
            }
        }
        Instances.Empty();
        bInitialized = false;
    }

    void Tick(float DeltaSeconds)
    {
        if (!bInitialized)
            return;

        for (TSubsystemBase* Instance : Instances)
            if (Instance)
                Instance->Tick(DeltaSeconds);
    }

    template <typename TSubsystem>
    TSubsystem* Get() const
    {
        static_assert(std::is_base_of_v<TSubsystemBase, TSubsystem>,
            "Requested subsystem does not derive from this collection's base.");
        for (TSubsystemBase* Instance : Instances)
            if (TSubsystem* Match = Cast<TSubsystem>(Instance))
                return Match;
        return nullptr;
    }

    const TArray<TSubsystemBase*>& GetSubsystems() const { return Instances; }
    bool IsInitialized() const { return bInitialized; }

private:
    RObject* Owner = nullptr;
    TArray<TSubsystemBase*> Instances;
    bool bInitialized = false;
};

RCLASS()
class Engine_API RPlayer : public RObject
{
    GENERATED()
public:
    RPlayer();
    ~RPlayer() override;

    Engine_API void InitializeSubsystems();
    Engine_API void DeinitializeSubsystems();
    Engine_API void TickSubsystems(float DeltaSeconds);
    Engine_API bool Possess(WPlayerUnit* Unit);
    WPlayerController* GetPlayerController() const { return PlayerController; }

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }

private:
    friend class WPlayerController;
    friend class RGameInstance;
    friend class WGameRule;
    Engine_API WPlayerController* SpawnPlayerController(RWorld* World, const FClassInfo* ControllerClass = nullptr);
    Engine_API void DestroyPlayerController();
    void SetPlayerController(WPlayerController* Controller) { PlayerController = Controller; }
    void SetGameRule(WGameRule* InGameRule) { GameRule = InGameRule; }
    WGameRule* GameRule = nullptr;
    FSubsystemCollection<RPlayerSubsystem> Subsystems;
    WPlayerController* PlayerController = nullptr;
};

RCLASS()
class Engine_API RGameInstance : public RObject
{
    GENERATED()
public:
    RGameInstance();
    ~RGameInstance() override;

    Engine_API void InitializeSubsystems();
    Engine_API void DeinitializeSubsystems();
    Engine_API void TickSubsystems(float DeltaSeconds);
    Engine_API RPlayer* CreatePlayer();
    Engine_API bool DestroyPlayer(RPlayer* Player);
    const TArray<RPlayer*>& GetPlayers() const { return Players; }

    template <typename TSubsystem>
    TSubsystem* GetSubsystem() const { return Subsystems.Get<TSubsystem>(); }

private:
    FSubsystemCollection<RGameInstanceSubsystem> Subsystems;
    TArray<RPlayer*> Players;
};
